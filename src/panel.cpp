#include "panel.hpp"
#include "media.hpp"
#include <arpa/inet.h>
#include <condition_variable>
#include <sys/random.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <spawn.h>
#include <signal.h>
#include <sstream>
#include <curl/curl.h>
namespace dl {
namespace {
string randomKey(){
    unsigned char bytes[12];
    if(getrandom(bytes,sizeof bytes,0)!=sizeof bytes)throw Error("Нет случайного кода панели.");
    string out;
    for(auto b:bytes){out+="0123456789abcdef"[b/16];out+="0123456789abcdef"[b%16];}
    return out;
}
string bytesOf(const fs::path& path){
    std::ifstream in(path,std::ios::binary);
    if(!in)return {};
    return {std::istreambuf_iterator<char>(in),{}};
}
struct Proc {
    int pid=-1;
    bool ended(){
        if(pid<1)return true;
        if(waitpid(pid,nullptr,WNOHANG)==pid){pid=-1;return true;}
        return false;
    }
    void start(vector<string> args,int from=-1,bool quiet=false){
        vector<char*> list;
        for(auto& s:args)list.push_back(s.data());
        list.push_back(nullptr);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        if(from>=0)posix_spawn_file_actions_adddup2(&actions,from,STDIN_FILENO);
        if(quiet)posix_spawn_file_actions_addopen(&actions,2,"/dev/null",O_WRONLY,0);
        pid_t child=-1;
        int e=posix_spawnp(&child,list[0],&actions,nullptr,list.data(),environ);
        posix_spawn_file_actions_destroy(&actions);
        if(e)throw Error("Не запущен "+args.front()+". Проверь установку.");
        pid=child;
    }
    void finish(){
        if(ended())return;
        kill(pid,SIGTERM);
        for(int i=0;i<30;++i){
            if(ended())return;
            usleep(15000);
        }
        kill(pid,SIGKILL);
        while(waitpid(pid,nullptr,0)<0&&errno==EINTR){}
        pid=-1;
    }
    ~Proc(){finish();}
};
struct Fd {
    int fd=-1;
    ~Fd(){if(fd>=0)close(fd);}
};
struct Temporary {
    fs::path path;
    Temporary(){
        string base=(fs::temp_directory_path()/"decklens-pip-XXXXXX").string();
        if(!mkdtemp(base.data()))throw Error("Не удалось создать временную папку панели.");
        path=base;
    }
    ~Temporary(){std::error_code ec;fs::remove_all(path,ec);}
};
void sendBytes(int fd,const string& data){
    size_t i=0;
    while(i<data.size()){
        auto n=send(fd,data.data()+i,data.size()-i,MSG_NOSIGNAL);
        if(n<=0)break;
        i+=n;
    }
}
void respond(int fd,const string& mime,const string& body,bool head=false,int status=200){
    string s=status==200?"200 OK":"404 Not Found";
    sendBytes(fd,"HTTP/1.1 "+s+"\r\nConnection: close\r\nContent-Type: "+mime+
              "\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n"
              "X-Frame-Options: DENY\r\nContent-Length: "+to_string(body.size())+"\r\n\r\n");
    if(!head)sendBytes(fd,body);
}
size_t addPicture(char* p,size_t size,size_t count,void* out){
    auto& data=*static_cast<string*>(out);
    if(data.size()+size*count>1500000)return 0;
    try{data.append(p,size*count);}catch(...){return 0;}
    return size*count;
}
string picture(const string& link){
    // Public images only. The API token is never attached to a media request.
    if(!link.starts_with("https://api-assets.clashroyale.com/")||link.size()>900||
       link.find_first_of("\r\n\t ")!=string::npos)return {};
    thread_local std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> h(curl_easy_init(),curl_easy_cleanup);
    if(!h)return {};
    curl_easy_reset(h.get());
    string data;
    curl_easy_setopt(h.get(),CURLOPT_NOSIGNAL,1L);
    curl_easy_setopt(h.get(),CURLOPT_TIMEOUT_MS,2200L);
    curl_easy_setopt(h.get(),CURLOPT_URL,link.c_str());
    curl_easy_setopt(h.get(),CURLOPT_WRITEFUNCTION,addPicture);
    curl_easy_setopt(h.get(),CURLOPT_WRITEDATA,&data);
    if(curl_easy_perform(h.get())!=CURLE_OK||!data.starts_with("\x89PNG\r\n\x1a\n"))return {};
    return data;
}
int sampleArt(const string& name){
    static const vector<string> names={"Hog Rider","Musketeer","Ice Golem","Ice Spirit",
                                       "Fireball","Skeletons","Cannon","The Log"};
    auto it=std::find(names.begin(),names.end(),name);
    return it==names.end()?-1:int(it-names.begin());
}
}
struct Panel::Server {
    Temporary tmp;
    Fd listener;
    Proc chrome;
    fs::path web=fs::canonical("/proc/self/exe").parent_path()/"web";
    string viewer="/"+randomKey()+"/",control=viewer+randomKey()+"/",origin;
    std::mutex lock;
    int version=0,session=0;
    uint64_t revision=0;
    std::condition_variable changed;
    // Call while holding lock. A waiting renderer wakes on content and signalling.
    void notify(){++revision;changed.notify_all();}
    bool missed=false;
    string state="null",offer,answer,jpeg;
    std::array<string,8> links{},names{};
    map<string,string> art;
    std::atomic<bool> hls{false},connected{false};
    vector<std::jthread> workers;
    std::jthread encoder;
    explicit Server(const Options& o){
        if(!fs::is_regular_file(web/"viewer.html")||!fs::is_regular_file(web/"sender.html"))
            throw Error("Нет папки web рядом с decklens.");
        string ip=localIP(o.ip);
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(o.pipPort);
        if(inet_pton(AF_INET,ip.c_str(),&addr.sin_addr)!=1)throw Error("Проверь IP панели.");
        listener.fd=socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
        int one=1;setsockopt(listener.fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one));
        if(listener.fd<0||bind(listener.fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))||
           listen(listener.fd,24))throw Error("Проверь адрес панели и порт --pip-port.");
        origin="http://"+ip+":"+to_string(o.pipPort);
        for(int i=0;i<6;++i)workers.emplace_back([this](std::stop_token s){serve(s);});
        encoder=std::jthread([this](std::stop_token s){
            try{encode(s);}catch(const Error& e){cerr<<"HLS — "<<e.what()<<'\n';}
        });
        if(!o.manualSender){
            try{chrome.start({"chromium","--headless=new","--disable-background-networking","--disable-sync",
                  "--disable-background-timer-throttling","--disable-renderer-backgrounding",
                  "--disable-default-apps","--no-first-run","--no-default-browser-check",
                  "--user-data-dir="+(tmp.path/"browser").string(),origin+control},-1,true);}
            catch(const Error& e){cerr<<e.what()<<'\n';}
        }
        cout<<"Safari на iPhone · только своя сеть · ссылка действует до выхода\n"<<origin+viewer<<std::endl;
        try{
            Proc qr;qr.start({"qrencode","-t","UTF8","-m","2",origin+viewer});
            while(!qr.ended()&&!stop)usleep(15000);
        }catch(const Error&){}
        for(int n=0;n<40&&!o.manualSender&&!stop&&!connected&&!chrome.ended();++n)usleep(50000);
        if(o.manualSender||!connected)
            cout<<"Если панель не запустилась, открой на ноутбуке в Chromium и оставь вкладку открытой\n"
                <<origin+control<<std::endl;
    }
    ~Server(){
        for(auto& w:workers)w.request_stop();
        encoder.request_stop();
        changed.notify_all();
        chrome.finish();
    }
    void encode(std::stop_token token){
        while(!token.stop_requested()&&!stop&&!hls)usleep(60000);
        if(stop||token.stop_requested())return;
        int p[2];
        if(pipe2(p,O_CLOEXEC))throw Error("Нет канала сериализации видео.");
        Fd in{p[0]},out{p[1]};
        Proc proc;
        proc.start({"ffmpeg","-hide_banner","-loglevel","error","-nostdin","-probesize","64",
            "-analyzeduration","1","-f","image2pipe","-framerate","10","-c:v","mjpeg","-i","pipe:0",
            "-an","-threads","2","-c:v","libx264","-tune","zerolatency","-preset","veryfast",
            "-profile:v","baseline","-pix_fmt","yuv420p","-crf","17","-g","6","-sc_threshold","0",
            "-f","hls","-hls_time","0.6","-hls_list_size","8","-hls_delete_threshold","4",
            "-hls_flags","delete_segments+independent_segments+temp_file",
            "-hls_segment_filename",(tmp.path/"s%d.ts").string(),(tmp.path/"v.m3u8").string()},in.fd);
        close(in.fd);in.fd=-1;
        fcntl(out.fd,F_SETFL,fcntl(out.fd,F_GETFL)|O_NONBLOCK);
        while(!token.stop_requested()&&!stop&&!proc.ended()){
            auto due=Clock::now()+std::chrono::milliseconds(100);
            string frame;
            {std::lock_guard g(lock);frame=jpeg;}
            size_t off=0;
            while(off<frame.size()&&!stop&&!token.stop_requested()){
                pollfd f{out.fd,POLLOUT,0};
                if(poll(&f,1,100)<=0)continue;
                auto n=write(out.fd,frame.data()+off,frame.size()-off);
                if(n<0&&(errno==EAGAIN||errno==EINTR))continue;
                if(n<=0)return;
                off+=n;
            }
            std::this_thread::sleep_until(due);
        }
    }
    string icon(int pos,int rev){
        string link,name;
        {
            std::lock_guard g(lock);
            if(version!=rev)return {};
            link=links[pos];name=names[pos];
            if(art.count(link))return art[link];
        }
        auto data=picture(link);
        if(!data.empty()){
            std::lock_guard g(lock);
            if(art.size()>=256)art.erase(art.begin());
            art[link]=data;
            return data;
        }
        int id=sampleArt(name);
        return id<0?"":bytesOf(web/"art"/(to_string(id)+".png"));
    }
    void serve(std::stop_token token){
        while(!token.stop_requested()&&!stop){
            pollfd f{listener.fd,POLLIN,0};
            if(poll(&f,1,150)<=0)continue;
            Fd client{accept4(listener.fd,nullptr,nullptr,SOCK_CLOEXEC)};
            if(client.fd<0)continue;
            timeval t{1,0};
            setsockopt(client.fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t));
            setsockopt(client.fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t));
            try{handle(client.fd,token);}catch(const std::exception&){respond(client.fd,"text/plain","",true,404);}
        }
    }
    void handle(int fd,std::stop_token token){
        string data;char buf[8192];
        auto more=[&]{
            auto n=recv(fd,buf,sizeof buf,0);
            if(n<=0)return false;
            data.append(buf,n);return true;
        };
        while(data.find("\r\n\r\n")==string::npos)if(data.size()>12000||!more())return;
        size_t boundary=data.find("\r\n\r\n");
        std::istringstream input(data.substr(0,boundary));
        string method,path,s,host,source;
        size_t length=0;
        input>>method>>path;
        std::getline(input,s);
        while(std::getline(input,s)){
            auto colon=s.find(':');
            if(colon==s.npos)continue;
            auto key=s.substr(0,colon);for(auto& c:key)c=std::tolower((unsigned char)c);
            auto val=clean(s.substr(colon+1));
            if(key=="content-length")length=std::stoul(val);
            else if(key=="host")host=val;
            else if(key=="origin")source=val;
        }
        bool head=method=="HEAD",post=method=="POST";
        if(host!=origin.substr(7)||!path.starts_with(viewer)||(!source.empty()&&source!=origin)||
           (!post&&!head&&method!="GET")||length>600000){respond(fd,"text/plain","",head,404);return;}
        while(data.size()<boundary+4+length)if(!more())return;
        string body=data.substr(boundary+4,length);
        if(auto q=path.find('?');q!=path.npos)path.resize(q);
        bool sender=path.starts_with(control);
        string route=path.substr(sender?control.size():viewer.size());
        string mime="application/json",result;
        if(route.empty()&&!post){
            mime="text/html; charset=utf-8";result=bytesOf(web/(sender?"sender.html":"viewer.html"));
        }else if(sender&&!post&&route.starts_with("icon/")){
            int ver=0,i=0;
            if(sscanf(route.c_str(),"icon/%d/%d",&ver,&i)==2&&i>=0&&i<8){
                mime="image/png";result=icon(i,ver);
            }
        }else if(!sender&&!post&&route=="v.m3u8"){
            hls=true;mime="application/vnd.apple.mpegurl";result=bytesOf(tmp.path/route);
        }else if(!sender&&!post&&route.size()<18&&route.starts_with("s")&&route.ends_with(".ts")&&
                 route.find_first_not_of("0123456789",1)==route.size()-3){
            mime="video/mp2t";result=bytesOf(tmp.path/route);
        }else{
            std::unique_lock g(lock);
            if(sender&&!post&&(route=="state"||route.starts_with("state/"))){
                connected=true;
                if(route=="state/"+to_string(revision)){
                    auto seen=revision;
                    changed.wait_for(g,std::chrono::milliseconds(750),[&]{
                        return token.stop_requested()||stop||revision!=seen;
                    });
                }
                result="{\"revision\":"+to_string(revision)+",\"version\":"+to_string(version)+",\"sid\":"+to_string(session)+",\"missed\":"+(missed?"true":"false")+",\"deck\":"+state+
                       ",\"answer\":"+(answer.empty()?"null":answer)+"}";
            }else if(sender&&post&&route=="frame"&&body.starts_with("\xff\xd8")){
                jpeg=std::move(body);result="{}";
            }else if(!sender&&post&&route=="join"){
                ++session;answer.clear();offer.clear();notify();result=to_string(session);
            }else if(!sender&&!post&&route=="offer/"+to_string(session)){
                result=offer.empty()?"null":offer;
            }else if(post&&route==(sender?"offer/":"answer/")+to_string(session)&&body.size()<65000){
                auto j=Json::parse(body);
                if(j["type"].text()!=(sender?"offer":"answer")||j["sdp"].text().empty())return;
                (sender?offer:answer)=j.dump();if(!sender)notify();
                result="{}";
            }else if(!sender&&post&&route=="fallback"){
                hls=true;result="{}";
            }
        }
        respond(fd,mime,result,head,result.empty()?404:200);
    }
};
Panel::Panel(const Options& o):server(std::make_unique<Server>(o)){}
Panel::~Panel()=default;
void Panel::clear(bool missed){
    auto& s=*server;
    std::lock_guard g(s.lock);
    s.missed=missed;s.state="null";++s.version;
    s.links={};s.names={};s.notify();
}
Json panelPayload(const Player& p,const History& h,int age,PanelView view){
    if(h.cards.size()!=8||h.count<1||h.count>h.total)throw Error("Неполная колода для панели.");
    const bool tentative=view==PanelView::Tentative;
    const bool live=view==PanelView::Live||tentative;
    auto subtitle=live?h.mode:p.clan;
    if(live&&age>=0)subtitle+=" · кэш "+to_string(age)+" с";
    auto doc=Json::object(),cards=Json::array();
    doc.put("name",Json::str(live?"DeckLens":p.name));
    doc.put("subtitle",Json::str(subtitle));
    doc.put("tentative",Json::num(tentative));
    auto source=tentative?"НЕ ПРОВЕРЕНО":view==PanelView::Demo?"ДЕМО":(p.approximate?"≈ ПРОГНОЗ":"ПРОГНОЗ");
    doc.put("source",Json::str(source));
    doc.put("rate",Json::str(to_string(h.count)+"/"+to_string(h.total)));
    doc.put("age",Json::num(age));
    for(size_t i=0;i<h.cards.size();++i){
        auto card=Json::object();
        card.put("title",Json::str(labelFor(h.cards[i])));
        card.put("form",Json::num(i<h.forms.size()?h.forms[i].kind:0));
        cards.push(card);
    }
    doc.put("cards",cards);
    return doc;
}
void Panel::show(const Player& p,const History& h,int age,PanelView view){
    auto state=panelPayload(p,h,age,view).dump();
    auto& s=*server;
    std::lock_guard g(s.lock);
    for(size_t i=0;i<h.cards.size();++i){
        s.links[i]=i<h.forms.size()?h.forms[i].image:"";
        s.names[i]=h.cards[i];
    }
    s.missed=false;s.state=std::move(state);++s.version;s.notify();
}
}
