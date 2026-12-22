#include "media.hpp"
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cstring>
#include <sstream>
#include <condition_variable>
namespace dl {
string localIP(string input){
    if(input!="auto"){
        in_addr a{};
        if(inet_pton(AF_INET,input.c_str(),&a)==1){
            auto ip=ntohl(a.s_addr);
            if(ip>>24==10||ip>>20==0xac1||ip>>16==0xc0a8||ip>>24==127)return input;
        }
        throw Error("Укажи частный IPv4 ноутбука после --rtmp.");
    }
    ifaddrs* list=nullptr;
    if(getifaddrs(&list))throw Error("Не удалось получить адрес интерфейса.");
    std::unique_ptr<ifaddrs,decltype(&freeifaddrs)> guard(list,freeifaddrs);
    for(auto* it=list;it;it=it->ifa_next){
        if(!it->ifa_addr||it->ifa_addr->sa_family!=AF_INET)continue;
        auto& addr=reinterpret_cast<sockaddr_in*>(it->ifa_addr)->sin_addr;
        auto ip=ntohl(addr.s_addr);
        bool lan=ip>>24==10||ip>>20==0xac1||ip>>16==0xc0a8;
        char buf[64];
        if(!inet_ntop(AF_INET,&addr,buf,sizeof(buf)))continue;
        if(lan)return buf;
    }
    throw Error("Укажи локальный IPv4 ноутбука после --rtmp. Посмотри ip -4 addr.");
}
// A child owns the write end of its pipe. No shell is involved.
struct Child {
    pid_t pid=-1;
    int fd=-1;
    Child()=default;
    Child(const Child&)=delete;
    void start(vector<string> args,int from=-1,int to=1){
        vector<char*> argv;
        for(auto& a:args)argv.push_back(a.data());
        argv.push_back(nullptr);
        int p[2];
        if(pipe2(p,O_CLOEXEC))throw Error("Не удалось создать канал видео.");
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        if(from>=0)posix_spawn_file_actions_adddup2(&actions,from,STDIN_FILENO);
        posix_spawn_file_actions_adddup2(&actions,p[1],to);
        pid_t child=-1;
        int e=posix_spawnp(&child,argv[0],&actions,nullptr,argv.data(),environ);
        posix_spawn_file_actions_destroy(&actions);
        close(p[1]);
        if(e){close(p[0]);throw Error(args.front()+" — "+strerror(e));}
        pid=child;fd=p[0];
    }
    ~Child(){
        if(fd>=0)close(fd);
        if(pid<1)return;
        auto reap=[&]{
            auto r=waitpid(pid,nullptr,WNOHANG);
            return r==pid||(r<0&&errno==ECHILD);
        };
        if(reap())return;
        kill(pid,SIGTERM);
        for(int i=0;i<20;++i){
            if(reap())return;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        kill(pid,SIGKILL);
        while(waitpid(pid,nullptr,0)<0&&errno==EINTR){}
    }
};
// FFmpeg 6.1 initializes prev_selected_n to zero. Waiting for it to be NaN
// delays the first frame until the frame-count fallback. Start at n=0 for
// all inputs, then handle timestamps, clock resets and missing timestamps.
static string frameFilter(const Options& o){
    const bool liveRtmp=o.live&&o.rtmp;
    const bool fast=(o.fast||o.live)&&o.video.empty();
    const string seconds=liveRtmp?"0.049":fast?"0.10":"0.24";
    const int fallback=liveRtmp?4:fast?7:15;
    return "select='eq(n,0)+gte(t-prev_selected_t,"+seconds+
           ")+lt(t,prev_selected_t)+gte(n-prev_selected_n,"+to_string(fallback)+")'";
}
class Pipe {
    Child air,decoder;
    bool receive(void* p,size_t bytes){
        auto* dst=static_cast<uint8_t*>(p);
        while(bytes){
            if(stop||cancel)return false;
            pollfd f{decoder.fd,POLLIN,0};
            int ready=poll(&f,1,160);
            if(ready<0&&errno!=EINTR)throw Error("Ошибка ожидания кадра.");
            if(ready<=0)continue;
            auto n=read(f.fd,dst,bytes);
            if(n<0&&errno==EINTR)continue;
            if(n<=0)return false;
            dst+=n;bytes-=n;
        }
        return true;
    }
public:
    std::atomic<bool> cancel{false};
    Pipe(const Options& o,bool single=false){
        bool captureOnce=o.cmd=="learn"||o.cmd=="calibrate";
        vector<string> cmd={"ffmpeg","-hide_banner","-nostdin","-loglevel",captureOnce?"fatal":"error","-threads","2"};
        auto add=[&](std::initializer_list<string> s){cmd.insert(cmd.end(),s);};
        if(!o.video.empty()){
            if(!fs::is_regular_file(o.video))throw Error("Проверь путь к изображению или видео.");
            add({"-protocol_whitelist","file","-i",fs::absolute(o.video).string()});
        }else if(o.rtmp){
            string endpoint="rtmp://"+o.ip+":"+to_string(o.port)+"/live/decklens";
            add({"-listen","1","-protocol_whitelist","rtmp,tcp","-analyzeduration",(o.fast||o.live)?"60000":"200000",
                 "-probesize",(o.fast||o.live)?"65536":"300000","-f","flv","-i",endpoint});
        }else if(o.x11){
            auto d=getenv("DISPLAY");
            if(!d)throw Error("Нет DISPLAY для X11.");
            cout<<"Выдели мышью изображение телефона в окне."<<std::endl;
            Child slop;slop.start({"slop","-f","%x %y %w %h"});
            char line[128]={};
            auto n=read(slop.fd,line,sizeof(line)-1);
            int x,y,w,h;
            if(n<=0||!(std::istringstream(line)>>x>>y>>w>>h)||w<220||h<450)
                throw Error("Не удалось получить область от slop.");
            add({"-f","x11grab","-framerate",(o.fast||o.live)?"10":"4","-video_size",to_string(w)+"x"+to_string(h),
                 "-i",string(d)+"+"+to_string(x)+","+to_string(y)});
        }else if(o.airplay){
            air.start({"uxplay","-rc","/dev/null","-n","DeckLens","-nh","-pw","-p","35000","-as","0",
                "-vsync","no","-vrtp","config-interval=1 ! rtph264depay ! h264parse ! avdec_h264 ! "
                "videorate drop-only=true ! video/x-raw,framerate=3/1 ! videoconvert ! jpegenc quality=95 ! "
                "fdsink sync=false fd=3"},-1,3);
            add({"-f","mjpeg","-i","pipe:0"});
        }else throw Error("Укажи --rtmp IP, --x11, --airplay или --video файл.");
        add({"-map","0:v:0","-an","-sn","-dn","-filter_threads","1"});
        if(single)add({"-frames:v","1"});
        else add({"-vf",frameFilter(o),"-fps_mode","passthrough"});
        add({"-pix_fmt","rgb24","-c:v","ppm","-threads","1","-f","image2pipe","-flush_packets","1","pipe:1"});
        decoder.start(std::move(cmd),air.fd);
    }
    bool next(Image& frame){
        string line;char c;
        for(int i=0;i<3;){
            if(!receive(&c,1))return false;
            line+=c;
            if(c=='\n')++i;
            if(line.size()>80)throw Error("Неверный заголовок кадра.");
        }
        string magic;int w=0,h=0,depth=0;
        if(!(std::istringstream(line)>>magic>>w>>h>>depth)||magic!="P6"||depth!=255||
           w<=0||h<=0||int64_t(w)*h>12000000)throw Error("Неожиданный формат или размер кадра FFmpeg.");
        frame.w=w;frame.h=h;frame.rgb.resize(w*h*3);
        return receive(frame.rgb.data(),frame.rgb.size());
    }
};
Image still(const fs::path& path){
    Options o;o.video=path;
    Pipe pipe(o,true);
    Image img;
    if(!pipe.next(img))throw Error("FFmpeg не прочитал файл.");
    return img;
}
// Keep only the newest complete live frame while doing OCR or waiting for the API.
static bool live(const Options& o,const std::function<bool(const Image&)>& visit,const std::function<void()>& onGap,
                 const std::function<double()>& checkDeadline,FrameTap* takeNewest){
    Pipe pipe(o);
    Image slot,current;
    bool ready=false,done=false,received=false;
    std::exception_ptr error;
    std::mutex lock;
    std::condition_variable cv;
    std::jthread reader([&](std::stop_token token){
        std::stop_callback cb(token,[&]{pipe.cancel=true;});
        Image input;
        try{
            while(pipe.next(input)){
                input.received=now();
                std::lock_guard g(lock);
                std::swap(input,slot);ready=true;
                cv.notify_one();
            }
        }catch(...){std::lock_guard g(lock);error=std::current_exception();}
        std::lock_guard g(lock);done=true;cv.notify_one();
    });
    // A long roster search can consume a fresh frame without waiting on
    // FFmpeg. Only the visitor thread calls the tap, never the reader.
    struct ResetTap {
        FrameTap* p;
        ~ResetTap(){if(p)*p={};}
    } reset{takeNewest};
    if(takeNewest)*takeNewest=[&]()->optional<Image>{
        std::lock_guard g(lock);
        if(!ready||done||stop)return {};
        ready=false;
        return std::move(slot);
    };
    double nextGap=now()+8;
    while(!stop){
        // A stalled RTMP source must not stretch an active OCR deadline to 8 s.
        double cutoff=checkDeadline?checkDeadline():0;
        double wake=cutoff>0?min(nextGap,cutoff):nextGap;
        std::unique_lock g(lock);
        if(!cv.wait_for(g,std::chrono::duration<double>(wake-now()),[&]{return ready||done;})){
            g.unlock();
            if(now()>=nextGap){
                if(onGap)onGap();
                cout<<"Нет новых кадров. Проверь трансляцию на телефоне."<<std::endl;
                nextGap=now()+8;
            }
            continue;
        }
        nextGap=now()+8;
        if(error)std::rethrow_exception(error);
        if(!ready)break;
        std::swap(current,slot);ready=false;g.unlock();
        if(!received)cout<<"Кадр "<<current.w<<"×"<<current.h<<std::endl;
        received=true;
        if(!visit(current))return false;
    }
    if(!received&&!stop)throw Error("FFmpeg не получил кадры. Проверь адрес, порт и вывод FFmpeg выше.");
    return !stop;
}
void frames(Options o,const std::function<bool(const Image&)>& visit,const std::function<void()>& onGap,
                 const std::function<double()>& checkDeadline,FrameTap* takeNewest){
    if(!o.video.empty()){
        Pipe pipe(o);
        Image frame;bool seen=false;
        while(!stop&&pipe.next(frame)){seen=true;if(!visit(frame))break;}
        if(!seen&&!stop)throw Error("Нет кадров в файле.");
        return;
    }
    if(o.rtmp){
        o.ip=localIP(o.ip);
        cout<<"RTMP без шифрования. Используй доверенную сеть.\nrtmp://"<<o.ip<<":"<<o.port
            <<"/live/decklens\nЕсли ключ отдельно, адрес заканчивается на /live, ключ decklens."<<std::endl;
    }
    do{
        if(o.rtmp)cout<<"Ожидаю трансляцию iPhone…"<<std::endl;
        if(!live(o,visit,onGap,checkDeadline,takeNewest)||!o.rtmp)return;
        if(onGap)onGap();
        cout<<"Поток закончился. Жду новое подключение."<<std::endl;
    }while(!stop);
}
optional<Layout> layout(){
    auto file=home()/"layout.json";
    if(!fs::exists(file))return {};
    auto list=load(file);
    Layout boxes;
    for(int i=0;i<3;++i){
        auto b=list.at(i);
        auto x=b.at(0).number(),y=b.at(1).number(),r=b.at(2).number(),z=b.at(3).number();
        if(list.size()!=3||b.size()!=4||x<0||y<0||r>800||z>280||x>r-12||y>z-8)
            throw Error("Некорректная калибровка. Сбрось через ./decklens reset-layout");
        boxes[i]={int(x),int(y),int(r-x),int(z-y)};
    }
    return boxes;
}
void saveLayout(const Layout& boxes){
    auto list=Json::array();
    for(auto b:boxes){
        auto row=Json::array();
        for(int n:{b.x,b.y,b.x+b.w,b.y+b.h})row.push(Json::num(n));
        list.push(row);
    }
    save(home()/"layout.json",list);
}
}

#if __has_include(<X11/Xlib.h>)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
namespace dl {
Layout selectBoxes(const Image& img){
    std::unique_ptr<Display,decltype(&XCloseDisplay)> d(XOpenDisplay(nullptr),XCloseDisplay);
    auto* disp=d.get();
    if(!disp)throw Error("Калибровке нужен X11. Проверь DISPLAY.");
    int screen=DefaultScreen(disp);
    Window w=XCreateSimpleWindow(disp,RootWindow(disp,screen),0,0,img.w,img.h,0,0,0);
    XSizeHints hints{};hints.flags=PMinSize|PMaxSize;
    hints.min_width=hints.max_width=img.w;hints.min_height=hints.max_height=img.h;
    XSetWMNormalHints(disp,w,&hints);
    Atom closeAtom=XInternAtom(disp,"WM_DELETE_WINDOW",False);
    XSetWMProtocols(disp,w,&closeAtom,1);
    XSelectInput(disp,w,ExposureMask|KeyPressMask|ButtonPressMask|ButtonReleaseMask|ButtonMotionMask);
    auto destroy=[](XImage* im){if(im)XDestroyImage(im);};
    std::unique_ptr<XImage,decltype(destroy)> picture(XCreateImage(disp,DefaultVisual(disp,screen),
        DefaultDepth(disp,screen),ZPixmap,0,nullptr,img.w,img.h,32,0),destroy);
    if(!picture)throw Error("X11 не создал изображение.");
    picture->data=static_cast<char*>(calloc(img.h,picture->bytes_per_line));
    if(!picture->data)throw std::bad_alloc();
    for(int y=0;y<img.h;++y)for(int x=0;x<img.w;++x){
        auto p=img.pixel(x,y);
        XPutPixel(picture.get(),x,y,(p[0]<<16)|(p[1]<<8)|p[2]);
    }
    auto gc=XCreateGC(disp,w,0,nullptr);
    XSetForeground(disp,gc,0x42ffb6);
    XSetLineAttributes(disp,gc,2,LineSolid,CapButt,JoinMiter);
    XMapRaised(disp,w);
    Layout boxes{};
    int n=0,x=0,y=0;
    bool dragging=false;
    const char* labels[]={"1/3  Nickname","2/3  Clan","3/3  Timer","Enter: save   R: reset"};
    cout<<"По очереди выдели ник, клан и таймер. Enter сохраняет, R сбрасывает, Esc отменяет."<<std::endl;
    while(!stop){
        XStoreName(disp,w,(string("DeckLens | ")+labels[n]).c_str());
        XPutImage(disp,w,gc,picture.get(),0,0,0,0,img.w,img.h);
        for(int i=0;i<n+int(dragging);++i){
            auto b=boxes[i];XDrawRectangle(disp,w,gc,b.x,b.y,b.w,b.h);
        }
        XFlush(disp);
        while(!stop&&!XPending(disp))std::this_thread::sleep_for(std::chrono::milliseconds(12));
        if(stop)break;
        XEvent e;XNextEvent(disp,&e);
        if(e.type==ClientMessage&&Atom(e.xclient.data.l[0])==closeAtom)break;
        if(e.type==KeyPress){
            auto key=XLookupKeysym(&e.xkey,0);
            if(key==0xff1b)break;
            if(key=='r'){n=0;dragging=false;}
            if(key==0xff0d&&n==3)return boxes;
        }
        if(e.type==ButtonPress&&n<3&&e.xbutton.button==1){
            x=e.xbutton.x;y=e.xbutton.y;dragging=true;boxes[n]={x,y,0,0};
        }
        if(dragging&&(e.type==MotionNotify||e.type==ButtonRelease)){
            int a=std::clamp(e.type==MotionNotify?e.xmotion.x:e.xbutton.x,0,img.w);
            int b=std::clamp(e.type==MotionNotify?e.xmotion.y:e.xbutton.y,0,img.h);
            boxes[n]={min(x,a),min(y,b),abs(a-x),abs(b-y)};
            if(e.type==ButtonRelease){
                dragging=false;
                if(boxes[n].w>=12&&boxes[n].h>=8)++n;
            }
        }
    }
    throw Error("Калибровка отменена.");
}
}
#else
namespace dl {
Layout selectBoxes(const Image&){throw Error("Для ручного выделения пересобери с libx11.");}
}
#endif
