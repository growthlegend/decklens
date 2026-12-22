"""Train a convolutional CTC decoder. Only the small folded weights ship to C++."""
import argparse
from pathlib import Path
import math
import struct
import time

import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

from nicknames import key, UNKNOWN_HAN, UNKNOWN_HANGUL

# Extra context helps separate look-alike Latin, Cyrillic and Greek glyphs.
# (input channels, output channels, kernel width, stride, dilation).
LAYERS = ((24, 96, 5, 2, 1), (96, 128, 5, 2, 1), (128, 192, 5, 1, 1),
          (192, 192, 5, 1, 2), (192, 192, 3, 1, 4))


def network(count):
    layers = []
    for cin, cout, size, stride, dilation in LAYERS:
        layers += [nn.Conv1d(cin, cout, size, stride, size//2*dilation, dilation, bias=False),
                   nn.BatchNorm1d(cout), nn.ReLU()]
    layers += [nn.Dropout(.12), nn.Conv1d(LAYERS[-1][1], count+1, 1)]
    with torch.no_grad():
        layers[-1].bias[0] = 3
    return nn.Sequential(*layers)


def export(net, alphabet, path):
    net.eval()
    convs = [torch.nn.utils.fusion.fuse_conv_bn_eval(net[i], net[i+1])
             for i in range(0, 3*len(LAYERS), 3)] + [net[-1]]
    with path.with_suffix(".tmp").open("wb") as stream:
        stream.write(b"DLNICK02")
        stream.write(struct.pack("<I", len(alphabet)))
        stream.write(np.array([ord(s) for s in alphabet], dtype="<u4").tobytes())
        for layer in convs:
            stream.write(layer.bias.detach().cpu().numpy().astype("<f4").tobytes())
            # Kernel, input, output order permits contiguous vector additions.
            stream.write(layer.weight.detach().permute(2, 1, 0).cpu().numpy().astype("<f4").tobytes())
    path.with_suffix(".tmp").replace(path)


def greedy(row, alphabet):
    out, prev = [], 0
    for index in row:
        if index and index != prev:
            out.append(alphabet[index-1])
        prev = index
    return "".join(out).strip()


@torch.no_grad()
def evaluate(net, data, alphabet, device, verbose=False, unknown=False):
    net.eval()
    x, y, lengths = data["x"], data["y"], (data["widths"]+3)//4
    matches, exact = 0, 0
    for start in range(0, len(x), 64):
        pixels = torch.from_numpy(x[start:start+64]).to(device).float()/255
        predicted = net(pixels).argmax(1).cpu().tolist()
        for i, row in enumerate(predicted, start):
            text = greedy(row[:lengths[i]], alphabet)
            target = "".join(alphabet[j-1] for j in y[i] if j)
            if unknown:
                marker = UNKNOWN_HAN if UNKNOWN_HAN in target else UNKNOWN_HANGUL
                matches += marker in text
            else:
                matches += key(text) == key(target)
            exact += target == text
            if verbose and i < 6:
                print(f"{target!r} -> {text!r}")
    return matches/len(x), exact/len(x)


def perturb(inp):
    # The four-column stride should not make a letter depend on where the
    # preceding glyph ended. Jitter inside the eight-pixel blank margins.
    n, height, width = inp.shape
    offset = torch.rand(n, 4, device=inp.device)*2-1
    theta = torch.zeros(n, 2, 3, device=inp.device)
    theta[:,0,0] = 1 + .006*offset[:,0]
    theta[:,1,1] = 1 + .035*offset[:,1]
    theta[:,0,2] = 6*offset[:,2]/width
    theta[:,1,2] = 1.2*offset[:,3]/height
    grid = F.affine_grid(theta, (n,1,height,width),align_corners=False)
    moved = F.grid_sample(inp[:,None], grid, align_corners=False)[:,0]
    return torch.where(torch.rand((n,1,1),device=inp.device) < .75, moved, inp)


def train(args):
    torch.manual_seed(args.seed)
    torch.set_num_threads(2)
    device = torch.device(args.device)
    gpu = device.type == "cuda"
    if gpu:
        torch.cuda.set_per_process_memory_fraction(.40)
        torch.set_float32_matmul_precision("high")
    print(torch.cuda.get_device_name(0) if gpu else "CPU", flush=True)
    alphabet = (args.data/"alphabet.txt").read_text(encoding="utf-8") + UNKNOWN_HAN + UNKNOWN_HANGUL
    parts = ["train", "extra"]
    if args.extended:
        alphabet += (args.data/"extension.txt").read_text(encoding="utf-8")
        parts += ["styles-train", "mixed-train", "balance-train"]
    files = [np.load(args.data/f"{part}.npz") for part in parts]
    samples = {k:np.concatenate([f[k] for f in files]) for k in ("x", "y", "widths")}
    dev = dict(np.load(args.data/"dev.npz"))
    unknown = dict(np.load(args.data/"unknown-dev.npz"))
    if args.extended:
        styles = dict(np.load(args.data/"styles-dev.npz"))
        mixed = dict(np.load(args.data/"mixed-dev.npz"))
    print(f"Training on {len(samples['x'])} rows, {len(alphabet)} labels including route markers")
    x = torch.from_numpy(samples["x"]).to(device)
    y = torch.from_numpy(samples["y"]).long().to(device)
    lengths = torch.from_numpy((samples["widths"]+3)//4).long()
    targets = (y > 0).sum(1).cpu()
    net = network(len(alphabet)).to(device)
    if args.resume:
        net.load_state_dict(torch.load(args.resume, weights_only=True, map_location=device))
    optimizer = torch.optim.AdamW(net.parameters(), lr=args.lr, fused=gpu, weight_decay=.0005)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer, args.steps, eta_min=args.lr*.05)
    scaler = torch.amp.GradScaler("cuda", enabled=gpu)
    start = time.monotonic()
    best, total = -1, 0
    for step in range(1, args.steps+1):
        ids = torch.randint(len(x), (args.batch,))
        indices = ids.to(device)
        inp = x[indices].float()/255
        if args.extended:
            inp = perturb(inp)
        inp = inp * (.85 + .25 * torch.rand((args.batch, 1, 1), device=device))
        net.train()
        optimizer.zero_grad(set_to_none=True)
        with torch.autocast(device_type=device.type, dtype=torch.float16, enabled=gpu):
            logits = net(inp)
        logp = logits.float().log_softmax(1).permute(2, 0, 1)
        loss = F.ctc_loss(logp, y[indices], lengths[ids], targets[ids], zero_infinity=True)
        scaler.scale(loss).backward()
        scaler.unscale_(optimizer)
        nn.utils.clip_grad_norm_(net.parameters(), 5.)
        scaler.step(optimizer)
        scaler.update()
        scheduler.step()
        total += float(loss.detach())
        if step % args.report == 0 or step == args.steps:
            success, exact = evaluate(net, dev, alphabet, device, verbose=step == args.steps)
            routed, _ = evaluate(net, unknown, alphabet, device, unknown=True)
            score = .8 * success + .2 * routed
            detail = ""
            if args.extended:
                decorated, _ = evaluate(net, styles, alphabet, device)
                markers, _ = evaluate(net, mixed, alphabet, device)
                rare, _ = evaluate(net, unknown, alphabet, device)
                score = .45 * success + .30 * decorated + .15 * markers + .10 * rare
                detail = f"styles={decorated:.2%} mixed={markers:.2%} rare={rare:.2%} "
            avg = total / ((step-1) % args.report + 1)
            total = 0
            if not math.isfinite(avg):
                raise ValueError("Non-finite training loss")
            if score > best:
                best = score
                torch.save(net.state_dict(), args.data/"best.pt")
                export(net, alphabet, args.data/"nick.bin")
            print(f"{step}/{args.steps} loss={avg:.3f} dev_key={success:.2%} exact={exact:.2%} "
                  f"routed={routed:.2%} {detail}best_score={best:.2%} elapsed={time.monotonic()-start:.1f}s", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--data", type=Path, default=Path("build/nicks"))
    parser.add_argument("--steps", type=int, default=18000)
    parser.add_argument("--report", type=int, default=500)
    parser.add_argument("--batch", type=int, default=64)
    parser.add_argument("--seed", type=int, default=1234)
    parser.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    parser.add_argument("--lr", type=float, default=.0018)
    parser.add_argument("--resume", type=Path)
    parser.add_argument("--extended", action="store_true")
    train(parser.parse_args())
