#include "core.hpp"
#include <glib.h>
#include <curl/curl.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/random.h>
#include <termios.h>
#include <unistd.h>
#include <sstream>
#include <iomanip>
#include <cctype>
#include <cstring>
#include <limits>
namespace dl {
std::atomic<bool> stop{false};
double now(){return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();}
string join(const vector<string>& a,const string& sep){
    string out;
    for(auto& s:a){if(!out.empty())out+=sep;out+=s;}
    return out;
}
string timer(int n){return to_string(n/60)+":"+(n%60<10?"0":"")+to_string(n%60);}
std::u32string chars(const string& s){
    if(!g_utf8_validate(s.data(),s.size(),nullptr))throw Error("Некорректный UTF-8.");
    glong n=0;
    auto u=g_utf8_to_ucs4_fast(s.data(),s.size(),&n);
    std::u32string result(u,u+n);
    g_free(u);
    return result;
}
string utf8(const std::u32string& s){
    string r;
    for(auto c:s){char buf[8];int n=g_unichar_to_utf8(c,buf);r.append(buf,n);}
    return r;
}
string hexpoints(const string& s){
    std::ostringstream o;
    for(auto c:chars(s))o<<" U+"<<std::uppercase<<std::hex<<std::setw(4)<<std::setfill('0')<<unsigned(c);
    return o.str();
}
string clean(const string& s){
    std::u32string out;
    bool space=false;
    auto u=chars(s);
    for(size_t i=0;i<u.size();++i){
        char32_t c=u[i];
        if(c=='<'){
            auto j=u.find('>',i+1);
            if(j!=u.npos&&j-i<=12){
                auto token=u.substr(i+1,j-i-1);
                if(token==U"/c"||token==U"c/"||(token.size()>1&&token[0]=='c'&&
                   token.find_first_not_of(U"0123456789",1)==token.npos)){i=j;continue;}
            }
        }
        if(g_unichar_isspace(c)){space=!out.empty(); continue;}
        if(g_unichar_iscntrl(c)||c==0xfeff||c==0xad||c==0x200b||c==0x200e||c==0x200f||
             (c>=0x202a&&c<=0x202e)||(c>=0x2060&&c<=0x206f))continue;
        if(space)out+=' ';
        space=false;out+=c;
    }
    return utf8(out);
}
string fold(const string& s){
    string plain=clean(s);
    auto n=g_utf8_normalize(plain.c_str(),-1,G_NORMALIZE_ALL_COMPOSE);
    auto f=g_utf8_casefold(n,-1);
    string r(f);g_free(f);g_free(n);return r;
}
// Translate whole scripts as well as mixed-script OCR. Never translate a tag.
static string translate(const string& s,bool latin){
    static const std::u32string ru=U"АВСЕНКМОРТХУІЈЅасеорхуікмвнтѕј",
                                en=U"ABCEHKMOPTXYIJSaceopxyikmbhtsj";
    auto u=chars(s);
    auto& from=latin?ru:en;
    auto& to=latin?en:ru;
    for(auto& c:u){auto pos=from.find(c);if(pos!=from.npos)c=to.at(pos);}
    return utf8(u);
}
vector<string> spellings(const string& s){
    auto original=clean(s);
    vector<string> out{original};
    for(auto& label:{translate(original,true),translate(original,false)}){
        bool ru=false,en=false;
        for(auto c:chars(fold(label))){
            ru|=c>=0x400&&c<=0x52f;
            en|=c>='a'&&c<='z';
        }
        if(ru&&en)continue;
        if(std::find(out.begin(),out.end(),label)==out.end())out.push_back(label);
    }
    return out;
}
string letters(const string& s){
    std::u32string out;
    for(auto c:chars(s))if(g_unichar_isalnum(c)||(g_unichar_ismark(c)&&c!=0xfe0f&&c!=0xfe0e))out+=c;
    return utf8(out);
}
string visual(const string& s){
    auto r=letters(translate(fold(s),true));
    for(auto& c:r){if(c=='0')c='o';else if(c=='1'||c=='i')c='l';}
    return r;
}
// OCR may split a word. Preserve punctuation so "ABC123×+" is a different clan.
// Do not drop emojis or merge look-alike letters at the exact matching stage.
// clean() folds Unicode whitespace, including thin and non-breaking spaces.
string nickKey(const string& s){
    auto key=fold(s);
    std::erase(key,' ');
    return key;
}
string clanKey(const string& s){
    auto key=translate(fold(s),true);
    std::erase(key,' ');
    return key;
}
string url(const string& s){
    constexpr char digits[]="0123456789ABCDEF";
    string out;
    for(unsigned char c:s){
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')out+=c;
        else{out+='%';out+=digits[c>>4];out+=digits[c&15];}
    }
    return out;
}
string tag(string s){
    s=clean(s);
    if(s.starts_with("#"))s.erase(0,1);
    for(auto& c:s)c=std::toupper((unsigned char)c);
    if(s.size()<3||s.size()>18||s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")!=s.npos)
        throw Error("Проверь игровой тег. В терминале оберни его в одинарные кавычки.");
    return "#"+s;
}
Json Json::parse(const string& s){
    if(s.size()>=std::numeric_limits<int>::max()||s.find('\0')!=s.npos)
        throw Error("Недопустимый размер или нулевой байт в JSON.");
    std::unique_ptr<json_tokener,decltype(&json_tokener_free)> parser(json_tokener_new(),json_tokener_free);
    if(!parser)throw std::bad_alloc();
    json_tokener_set_flags(parser.get(),JSON_TOKENER_STRICT|JSON_TOKENER_VALIDATE_UTF8);
    Json value(json_tokener_parse_ex(parser.get(),s.c_str(),int(s.size())+1));
    if(!value.p||json_tokener_get_error(parser.get())!=json_tokener_success)
        throw Error("Не удалось разобрать JSON.");
    return value;
}
fs::path home(){
    auto x=std::getenv("XDG_CONFIG_HOME"),h=std::getenv("HOME");
    if(x&&*x)return fs::path(x)/"decklens";
    if(!h)throw Error("Не задан HOME.");
    return fs::path(h)/".config/decklens";
}
Json load(const fs::path& file,bool secret,int64_t limit){
    struct stat st{};
    if(lstat(file.c_str(),&st)||!S_ISREG(st.st_mode)||st.st_size>limit)
        throw Error("Проверь файл "+file.string());
    if(secret&&((st.st_mode&077)||st.st_uid!=getuid()))throw Error("Проверь владельца и установи chmod 600 "+file.string());
    std::ifstream in(file);
    return Json::parse(string(std::istreambuf_iterator<char>(in),{}));
}
void save(const fs::path& file,const Json& j){
    if(fs::create_directories(file.parent_path()))chmod(file.parent_path().c_str(),0700);
    string temp=file.string()+".XXXXXX",bytes=j.dump();
    int fd=mkstemp(temp.data());
    if(fd<0)throw Error("Не удалось создать файл настроек.");
    bool ok=write(fd,bytes.data(),bytes.size())==ssize_t(bytes.size())&&fsync(fd)==0;
    if(close(fd)!=0||!ok||rename(temp.c_str(),file.c_str())!=0){
        unlink(temp.c_str());throw Error("Не удалось сохранить настройки.");
    }
}
Settings Settings::read(bool optional){
    auto file=home()/"settings.json";
    if(!fs::exists(file)){
        if(optional)return {};
        throw Error("Сначала выполни ./decklens setup");
    }
    auto j=load(file,true);
    Settings c{j["royale"].text(),j["telegram"].text(),j["chat"].number()};
    if(c.key.empty()&&!optional)throw Error("Выполни ./decklens setup");
    return c;
}
void Settings::write()const{
    Json j=Json::object(); j.put("royale",Json::str(key));
    if(!bot.empty()&&chat){j.put("telegram",Json::str(bot));j.put("chat",Json::num(chat));}
    save(home()/"settings.json",j);
}
void init_network(){
    if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)throw Error("Не удалось запустить libcurl.");
}
static size_t append(char* data,size_t n,size_t size,void* ptr){
    auto& bytes=*static_cast<string*>(ptr);
    if(bytes.size()+n*size>5000000)return 0;
    try{bytes.append(data,n*size);}catch(...){return 0;}
    return n*size;
}
static int progress(void*,curl_off_t,curl_off_t,curl_off_t,curl_off_t){return stop?1:0;}
static string request(const string& endpoint,const string& token,const string& payload,double until=0){
    // Reuse TLS connections on each thread. Do not follow redirects with credentials.
    thread_local std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> handle(curl_easy_init(),curl_easy_cleanup);
    auto* h=handle.get();
    if(!h)throw Error("Нет HTTP-клиента.");
    bool game=payload.empty();
    string service=game?"Clash Royale":"Telegram",out;
    if(token.find_first_of("\r\n")!=string::npos)throw Error("Неверный формат ключа.");
    string header=game?"Authorization: Bearer "+token:"Content-Type: application/json";
    std::unique_ptr<curl_slist,decltype(&curl_slist_free_all)> headers(curl_slist_append(nullptr,header.c_str()),curl_slist_free_all);
    if(!headers)throw std::bad_alloc();
    curl_easy_reset(h);
    curl_easy_setopt(h,CURLOPT_URL,endpoint.c_str());
    curl_easy_setopt(h,CURLOPT_HTTPHEADER,headers.get());
    curl_easy_setopt(h,CURLOPT_USERAGENT,"DeckLens/5.5");
    curl_easy_setopt(h,CURLOPT_NOSIGNAL,1L);
    long timeout=game?6000L:16000L;
    if(until>0){
        timeout=min(timeout,long((until-now())*1000));
        if(timeout<1)throw Miss("Время поиска истекло.");
    }
    curl_easy_setopt(h,CURLOPT_CONNECTTIMEOUT_MS,min(3500L,timeout));
    curl_easy_setopt(h,CURLOPT_TIMEOUT_MS,timeout);
    curl_easy_setopt(h,CURLOPT_ACCEPT_ENCODING,"");
    curl_easy_setopt(h,CURLOPT_WRITEFUNCTION,append);
    curl_easy_setopt(h,CURLOPT_WRITEDATA,&out);
    curl_easy_setopt(h,CURLOPT_XFERINFOFUNCTION,progress);
    curl_easy_setopt(h,CURLOPT_NOPROGRESS,0L);
    if(!game)curl_easy_setopt(h,CURLOPT_POSTFIELDS,payload.c_str());
    auto status=curl_easy_perform(h);
    if(until>0&&status==CURLE_OPERATION_TIMEDOUT)throw Miss("Ответ API не успел прийти за отведённое время.");
    if(status!=CURLE_OK)throw Error(service+" — "+curl_easy_strerror(status));
    long http=0;curl_easy_getinfo(h,CURLINFO_RESPONSE_CODE,&http);
    if(http==400&&until>0)throw BadQuery("API отклонил параметры поиска.");
    if(game&&(http==404||http==410))throw NotFound("Clash Royale — HTTP "+to_string(http)+".");
    if(http==429)throw Error(service+" — лимит запросов, подожди.");
    if(http==403||http==401)throw Error(service+(game?" — проверь ключ и внешний IP.":" — проверь токен и доступ к чату."));
    if(http<200||http>=300)throw Error(service+" — HTTP "+to_string(http)+". Запрос не завершён.");
    return out;
}
string get_game(const string& key,const string& path,double until){
    if(key.empty())throw Error("Нужен ключ Clash Royale.");
    return request("https://api.clashroyale.com/v1"+path,key,"",until);
}
// One connection pool per event loop. Easy handles, paths, response bodies and
// authorization headers live only for this batch. No redirects with credentials.
void gameBatch(const string& key,const vector<string>& paths,double until,
               const OnReply& accept,bool trace,PriorityRequest* urgent){
    if(key.empty()||key.find_first_of("\r\n")!=string::npos)throw Error("Проверь ключ Clash Royale.");
    using Pool=std::unique_ptr<CURLM,decltype(&curl_multi_cleanup)>;
    thread_local Pool pool(curl_multi_init(),curl_multi_cleanup);
    if(!pool)throw Error("Нет HTTP-клиента.");
    auto require=[](CURLMcode code){
        if(code!=CURLM_OK)throw Error(string("Ошибка соединения с API — ")+curl_multi_strerror(code));
    };
    require(curl_multi_setopt(pool.get(),CURLMOPT_MAX_HOST_CONNECTIONS,long(rosterWidth)));
    require(curl_multi_setopt(pool.get(),CURLMOPT_PIPELINING,long(CURLPIPE_MULTIPLEX)));
    std::unique_ptr<curl_slist,decltype(&curl_slist_free_all)> headers(
        curl_slist_append(nullptr,("Authorization: Bearer "+key).c_str()),curl_slist_free_all);
    if(!headers)throw std::bad_alloc();
    struct Transfer{
        CURLM* owner=nullptr;
        CURL* h=nullptr;
        double start=0;
        size_t index=0;
        string body;
        ~Transfer(){
            if(owner)curl_multi_remove_handle(owner,h);
            if(h)curl_easy_cleanup(h);
        }
    };
    map<CURL*,std::unique_ptr<Transfer>> active;
    size_t index=0;
    double next=0;
    bool cancelled=false,historyStarted=false;
    const auto historyIndex=paths.size();
    auto wantLog=[&]{return urgent&&!urgent->path.empty()&&!historyStarted;};
    auto pending=[&]{return !cancelled&&index<paths.size();};
    auto allowLateRosters=[&]{return historyStarted&&urgent->allowPartial;};
    auto start=[&](size_t i,const string& path,double end){
        auto job=std::make_unique<Transfer>();
        auto* h=job->h=curl_easy_init();
        if(!h)throw Error("Нет HTTP-клиента.");
        job->index=i;
        string endpoint="https://api.clashroyale.com/v1"+path;
        long ms=long((end-now())*1000);
        if(ms<1)throw Miss("Время поиска истекло.");
        curl_easy_setopt(h,CURLOPT_URL,endpoint.c_str());
        curl_easy_setopt(h,CURLOPT_HTTPHEADER,headers.get());
        curl_easy_setopt(h,CURLOPT_USERAGENT,"DeckLens/5.5");
        curl_easy_setopt(h,CURLOPT_NOSIGNAL,1L);
        curl_easy_setopt(h,CURLOPT_CONNECTTIMEOUT_MS,min(3500L,ms));
        curl_easy_setopt(h,CURLOPT_TIMEOUT_MS,ms);
        curl_easy_setopt(h,CURLOPT_ACCEPT_ENCODING,"");
        curl_easy_setopt(h,CURLOPT_WRITEFUNCTION,append);
        curl_easy_setopt(h,CURLOPT_WRITEDATA,&job->body);
        require(curl_multi_add_handle(pool.get(),h));
        job->owner=pool.get();
        job->start=now();
        active.emplace(h,std::move(job));
    };
    while(pending()||wantLog()||!active.empty()){
        if(stop)throw Error("Остановлено.");
        // The match just released a connection. Schedule its log ahead of any
        // new rosters. Both stages still share the original absolute deadline.
        if(wantLog()){
            start(historyIndex,urgent->path,urgent->deadline);
            historyStarted=true;
        }
        double end=historyStarted?urgent->deadline:until;
        if(now()>=end)throw Miss("Время поиска истекло.");
        if(pending()&&now()>=until){
            if(!allowLateRosters())throw Miss("Время проверки составов истекло.");
            cancelled=true;
        }
        // Launch a first wave immediately. Only subsequent roster probes
        // are paced. A completed response is never held by this limiter.
        while(pending()&&active.size()<rosterWidth&&(index<rosterWidth||now()>=next)){
            start(index,paths[index],until);
            if(++index>=rosterWidth)next=now()+rosterSpacing;
        }
        int running=0,remaining=0;
        require(curl_multi_perform(pool.get(),&running));
        optional<string> historyBody;
        while(auto* msg=curl_multi_info_read(pool.get(),&remaining)){
            if(msg->msg!=CURLMSG_DONE)continue;
            CURL* h=msg->easy_handle;
            auto& job=*active.at(h);
            bool log=job.index==historyIndex;
            auto& path=log?urgent->path:paths[job.index];
            if(msg->data.result==CURLE_OPERATION_TIMEDOUT||now()>=(log?urgent->deadline:until)){
                if(!log&&allowLateRosters()&&msg->data.result==CURLE_OPERATION_TIMEDOUT){
                    active.erase(h);
                    continue;
                }
                if(log||!allowLateRosters())throw Miss("Ответ API не успел прийти за отведённое время.");
            }
            if(msg->data.result!=CURLE_OK)
                throw Error(string("Clash Royale — ")+curl_easy_strerror(msg->data.result));
            long status=0;curl_easy_getinfo(h,CURLINFO_RESPONSE_CODE,&status);
            // Some seasons expose only one leaderboard. Explicitly signal a
            // missing board to its reader without losing the other response.
            if(path.starts_with("/locations/")&&(status==400||status==404||status==410)){
                if(trace)cout<<"Рейтинг недоступен · HTTP "<<status<<std::endl;
                accept(job.index,{});
                active.erase(h);
                continue;
            }
            if(urgent&&urgent->allowPartial&&path.ends_with("/members")&&(status==404||status==410)){
                if(trace)cout<<"Клан недоступен · HTTP "<<status<<" · проверка неполная"<<std::endl;
                accept(job.index,{});
                active.erase(h);
                continue;
            }
            if(status==400)throw BadQuery("API отклонил параметры поиска.");
            if(status==404||status==410)throw NotFound("Clash Royale — HTTP "+to_string(status)+".");
            if(status==429)throw Error("Clash Royale — лимит запросов, подожди.");
            if(status==403||status==401)throw Error("Clash Royale — проверь ключ и внешний IP.");
            if(status<200||status>=300)throw Error("Clash Royale — HTTP "+to_string(status)+".");
            if(trace)cout<<(path.ends_with("/battlelog")?"Журнал":path.ends_with("/members")?"Состав":
                            path.starts_with("/locations/")?"Рейтинг":path.starts_with("/players/")?"Профиль":"Клан")
                        <<" · "<<std::lround((now()-job.start)*1000)<<" мс."<<std::endl;
            if(log)historyBody=std::move(job.body);
            else if(accept(job.index,job.body))cancelled=true;
            active.erase(h);
        }
        // Check already delivered rosters for conflicts before rendering. Never
        // wait on a connection that has not replied to publish a tentative hit.
        if(historyBody)urgent->ready(*historyBody);
        if(wantLog())continue;
        if(!pending()&&active.empty())break;
        double wake=min(end,now()+.05);
        if(pending()&&active.size()<rosterWidth)wake=min(wake,next);
        int wait=int(std::ceil((wake-now())*1000));
        if(wait>0)require(curl_multi_poll(pool.get(),nullptr,0,wait,nullptr));
    }
}
static Json tg(const string& bot,const string& method,const Json& args){
    auto p=bot.find(':');
    if(p==string::npos||!p||p+1>=bot.size()||bot.find_first_not_of("0123456789")!=p||
        bot.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-",p+1)!=string::npos)
        throw Error("Проверь формат токена Telegram.");
    auto r=Json::parse(request("https://api.telegram.org/bot"+bot+"/"+method,"",args.dump()));
    if(!r["ok"].yes())throw Error("Telegram отклонил запрос.");
    return r["result"];
}
void Settings::notify(const string& msg)const{
    if(!chat||bot.empty())throw Error("Telegram не привязан. Запусти ./decklens setup");
    Json j=Json::object();j.put("chat_id",Json::num(chat));j.put("text",Json::str(msg));
    tg(bot,"sendMessage",j);
}
static string secret(const string& prompt){
    cout<<prompt<<std::flush;
    termios orig{},hidden{};
    bool tty=isatty(0);
    if(tty){
        if(tcgetattr(0,&orig))throw Error("Не удалось прочитать параметры терминала.");
        hidden=orig;hidden.c_lflag&=~ECHO;
        if(tcsetattr(0,TCSANOW,&hidden))throw Error("Не удалось скрыть ввод.");
    }
    string v;std::getline(std::cin,v);
    if(tty)tcsetattr(0,TCSANOW,&orig);
    cout<<'\n';
    if(stop||!std::cin)throw Error("Ввод отменён.");
    return clean(v);
}
void setup(){
    auto s=Settings::read(true);
    auto key=secret("Ключ Clash Royale (Enter сохраняет текущий) > ");
    if(key.starts_with("Bearer "))key.erase(0,7);
    if(!key.empty())s.key=key;
    if(s.key.empty())throw Error("Нужен ключ с developer.clashroyale.com.");
    s.write();
    auto bot=secret("Токен Telegram (Enter пропускает, минус отвязывает) > ");
    if(bot.empty())return;
    if(bot=="-"){s.bot.clear();s.chat=0;s.write();return;}
    auto name=tg(bot,"getMe",Json::object())["username"].text();
    unsigned char randbytes[8];
    if(getrandom(randbytes,8,0)!=8)throw Error("Не удалось создать код привязки.");
    string code;
    for(auto c:randbytes){code+="0123456789abcdef"[c>>4];code+="0123456789abcdef"[c&15];}
    cout<<"В течение 2 минут отправь в личный чат @"<<name<<"\n/start "<<code<<std::endl;
    int64_t offset=0;
    for(double limit=now()+120;!stop&&now()<limit;){
        Json a=Json::object();a.put("offset",Json::num(offset));a.put("timeout",Json::num(8));
        a.put("allowed_updates",Json::parse(R"(["message"])"));
        auto updates=tg(bot,"getUpdates",a);
        for(size_t i=0;i<updates.size();++i){
            auto u=updates.at(i),m=u["message"],chat=m["chat"];
            offset=u["update_id"].number()+1;
            if(now()<=limit&&chat["type"].text()=="private"&&chat["id"].number()>0&&
               chat["id"].number()==m["from"]["id"].number()&&m["text"].text()=="/start "+code){
                s.bot=bot;s.chat=chat["id"].number();s.write();
                cout<<"Чат привязан. Проверь ./decklens ping\n";return;
            }
        }
    }
    throw Error("Время привязки вышло.");
}
}
