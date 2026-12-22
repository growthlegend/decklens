"""Recognize individual characters in CTC slots outside the small line alphabet."""
from argparse import ArgumentParser
import random
import time

import numpy as np
from PIL import Image, ImageOps
import torch
from torch import nn
from torch.nn import functional as F
from render_cjk import DATA, HAN, KOREAN

LAYERS = ((1, 24, 1), (24, 32, 2), (32, 48, 1), (48, 64, 2), (64, 96, 1), (96, 96, 2))
FEATURES = 128
CLASSES = len(HAN) + len(KOREAN)


class GlyphNet(nn.Module):
    def __init__(self):
        super().__init__()
        layers = []
        for cin, cout, stride in LAYERS:
            layers += [nn.Conv2d(cin, cout, 3, stride, 1, bias=False), nn.BatchNorm2d(cout), nn.ReLU()]
        self.layers = nn.Sequential(*layers)
        self.project = nn.Linear(4*4*LAYERS[-1][1], FEATURES)
        self.centers = nn.Parameter(torch.randn(CLASSES, FEATURES)*.03)

    def forward(self, x):
        x = self.layers(x).permute(0, 2, 3, 1).flatten(1)
        features = F.normalize(self.project(x).float())
        return F.linear(features, F.normalize(self.centers))


@torch.no_grad()
def export(net, path):
    """Fold batch normalization and quantize only the normalized class vectors."""
    net.eval()
    with path.with_suffix(".tmp").open("wb") as stream:
        stream.write(b"DLCJK001")
        for i in range(0, len(net.layers), 3):
            conv = torch.nn.utils.fusion.fuse_conv_bn_eval(net.layers[i], net.layers[i+1])
            stream.write(conv.bias.cpu().numpy().astype("<f4").tobytes())
            stream.write(conv.weight.permute(2, 3, 1, 0).cpu().numpy().astype("<f4").tobytes())
        stream.write(net.project.bias.cpu().numpy().astype("<f4").tobytes())
        stream.write(net.project.weight.T.cpu().numpy().astype("<f4").tobytes())
        centers = F.normalize(net.centers)
        scale = 127/centers.abs().amax(dim=1, keepdim=True)
        stream.write((centers * scale).round().to(torch.int8).cpu().numpy().tobytes())
    path.with_suffix(".tmp").replace(path)


def validation():
    # Held-out strings including an unknown character. Training uses standalone
    # glyphs, so this measures recognition after splitting actual lines.
    pixels, targets = [], []
    alpha = set((DATA/"alphabet.txt").read_text())
    for i, line in enumerate((DATA/"unknown-dev.tsv").read_text().splitlines()):
        _, _, text = line.split("\t")
        with Image.open(DATA/"unknown-dev"/f"{i}.pgm") as im:
            row = ImageOps.invert(ImageOps.crop(im, 14))
            length = row.width/len(text)
            for pos, c in enumerate(text):
                if c in alpha:
                    continue
                start = round(length*pos)
                end = round(length*(pos+1))
                tile = row.crop((start, 0, end, row.height)).resize((32,32), Image.Resampling.BILINEAR)
                pixels.append(np.array(tile))
                targets.append(ord(c)-HAN.start if ord(c) in HAN else len(HAN)+ord(c)-KOREAN.start)
    return torch.from_numpy(np.stack(pixels))[:, None], torch.tensor(targets)


@torch.no_grad()
def batch(glyphs, count, device):
    def rand(*shape):
        return torch.rand(shape, device=device)
    y = torch.randint(CLASSES, (count,), device=device)
    kor = y >= len(HAN)
    style = (rand(count)*3).long() + (rand(count)<.30).long()*3
    x = glyphs[0][style, y % len(HAN)]
    x = torch.where(kor[:,None,None], glyphs[1][style//3, (y-len(HAN)) % len(KOREAN)], x)
    x = x.float()[:,None]/255
    # Variation in line height, proportional stretch, stroke, subpixel origin
    # and thresholding. Downsample before binarizing like a phone-size capture.
    thick = F.max_pool2d(x,3,1,1)
    x = torch.where(rand(count,1,1,1)<.20, thick, x)
    scale = .88 + .16*rand(count,2)
    scale[:,0] -= kor.float()*.06
    offsets = (rand(count,2)-.5)*.135
    theta = torch.cat((torch.diag_embed(scale),offsets[:,:,None]),2)
    edge = random.randint(18,33)
    grid = F.affine_grid(theta, (count,1,edge,edge), align_corners=False)
    x = F.grid_sample(F.avg_pool2d(x,2), grid, align_corners=False)
    gain = 3 + rand(count,1,1,1)**2*50
    x = (.5 + (x-(.34+.30*rand(count,1,1,1))) * gain).clamp_(0,1)
    x = F.interpolate(x, (32,32), mode="bilinear", align_corners=False)
    return x, y


def train(args):
    torch.manual_seed(args.seed)
    random.seed(args.seed)
    torch.set_num_threads(2)
    device = torch.device(args.device)
    gpu = device.type == "cuda"
    if gpu:
        torch.cuda.set_per_process_memory_fraction(.40)
        torch.set_float32_matmul_precision("high")
    glyphs = [torch.from_numpy(np.load(DATA/f"{name}.npy")).to(device) for name in ("han", "kor")]
    valid, labels = (v.to(device) for v in validation())
    print(torch.cuda.get_device_name(0) if gpu else "CPU", CLASSES, len(labels), flush=True)
    net = GlyphNet().to(device=device,memory_format=torch.channels_last)
    if args.resume:
        net.load_state_dict(torch.load(args.resume, weights_only=True, map_location=device))
    optimizer = torch.optim.AdamW(net.parameters(),lr=args.lr,weight_decay=.002,fused=gpu)
    schedule = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer,args.steps,eta_min=args.lr*.05)
    scaler = torch.amp.GradScaler("cuda",enabled=gpu)
    start, best, correct = time.monotonic(), -1, 0
    for step in range(1,args.steps+1):
        net.train()
        x, y = batch(glyphs,args.batch,device)
        optimizer.zero_grad(set_to_none=True)
        with torch.autocast(device_type=device.type, dtype=torch.float16, enabled=gpu):
            logits = net(x)
            loss = F.cross_entropy(logits*40,y)
        scaler.scale(loss).backward()
        scaler.step(optimizer)
        scaler.update()
        schedule.step()
        correct += (logits.detach().argmax(1)==y).float().mean().item()
        if step%args.report == 0 or step == args.steps:
            net.eval()
            with torch.no_grad():
                preds = torch.cat([net(x.float()/255).argmax(1) for x in valid.split(128)])
            score = (preds==labels).float().mean().item()
            if score>best:
                torch.save(net.state_dict(),DATA/"best-cjk.pt")
                export(net,DATA/"cjk.bin")
                best = score
            train_acc = correct/((step-1)%args.report+1)
            correct = 0
            print(f"{step}/{args.steps} train={train_acc:.2%} dev_char={score:.2%} best={best:.2%} "
                  f"elapsed={time.monotonic()-start:.1f}s", flush=True)


if __name__ == "__main__":
    p = ArgumentParser()
    p.add_argument("--device",default="cuda" if torch.cuda.is_available() else "cpu")
    p.add_argument("--batch",type=int,default=320)
    p.add_argument("--steps",type=int,default=24000)
    p.add_argument("--lr",type=float,default=.0025)
    p.add_argument("--report",type=int,default=500)
    p.add_argument("--seed",type=int,default=391)
    p.add_argument("--resume")
    train(p.parse_args())
