#include "panel.hpp"
#include "live.hpp"
#include "index.hpp"
#include "search.hpp"
#include "catalog.hpp"
#include "vision.hpp"
#include <csignal>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <sys/stat.h>
namespace dl {
static void help(){
    cout<<"DeckLens "<<version<<R"( · C++20
  ./decklens setup
  ./decklens demo
  ./decklens languages
  ./decklens learn screenshot.png 'Имя✨' 'Клан'
  ./decklens learn 'Имя✨' 'Клан' --rtmp 192.168.31.17
  ./decklens ping
  ./decklens clans 'АВС123' --debug-api
  ./decklens watch --live --rtmp 192.168.31.17 --pip [--db] [--tentative] [--budget-ms 10000]
  ./decklens find AIRON JAPAN --live [--tentative] [--debug-api]
  ./decklens watch --live --db --tentative --me '#MYTAG' --pip --rtmp 192.168.31.17
  ./decklens find 'A i r o n' --live --tentative --no-clan [--me '#MYTAG']
  ./decklens db status [--db-path FILE]
  ./decklens db sync [--me '#MYTAG'] [--clan-tag '#CLAN'] [--requests 25]
  ./decklens db sync --countries [--requests 25]
  ./decklens db import players.jsonl [--reserve-gib 200]
  ./decklens db find 'Nickname' ['Clan Name' | --no-clan]
  ./decklens find AIRON JAPAN --live --tentative --db [--db-path FILE]
  ./decklens scan screenshot.png --debug-ocr [--no-clan]
  ./decklens badges catalog.json badges/
  ./decklens warm JAPAN [AIRON] [--refresh]
  ./decklens find AIRON JAPAN --fast
  ./decklens watch --fast --rtmp 192.168.31.17 --pip
  ./decklens panel --rtmp 192.168.31.17
  ./decklens recent '#MYTAG' 'АВС123'
  ./decklens members '#CLANTAG'
  ./decklens find 'Nickname' 'Clan Name'
  ./decklens tag '#PLAYERTAG'
  ./decklens scan screenshot.png [--dump-ocr crops] [--runs 10]
  ./decklens watch --rtmp 192.168.31.17 [--preview] [--debug-ocr]
  ./decklens watch --video replay.mp4 [--debug-ocr]
  ./decklens calibrate [screenshot.png | --rtmp IP]
  ./decklens reset-layout

Другие источники видео    --airplay, --x11
Дополнительные параметры  --port 1935, --lang auto|all|eng+rus
                         --pip, --pip-port 8765, --manual-sender, --fast
                         --nick-lang jpn+eng, --clan-lang ara+eng, --no-examples, --no-nick-model
                         --mode auto|classic|pvp|pathoflegend, --me '#MYTAG'
                         --clan-tag '#CLANTAG', --debug-api, --dump-ocr DIR
Любой локальный файл с --video запускает только проверку OCR.
)";
}
static string inputTag(const string& raw){
    auto id=tag(raw);
    if(id.find('O')!=id.npos){
        auto suggestion=id;
        std::replace(suggestion.begin(),suggestion.end(),'O','0');
        cerr<<"В теге "<<id<<" есть буква O. Проверь вариант с нулём "<<suggestion<<".\n";
    }
    return id;
}
static Options parse(int argc,char** argv){
    bool budgetSpecified=false,reserveSpecified=false,requestsSpecified=false;
    Options o;o.cmd=argc<2?"help":argv[1];
    for(int i=2;i<argc;++i){
        string a=argv[i];
        auto next=[&]()->string{
            if(++i>=argc||string(argv[i]).starts_with("--"))throw Error("Нужно значение для "+a);
            return argv[i];
        };
        auto integer=[&](){
            auto s=next();
            if(s.empty()||s.size()>5||s.find_first_not_of("0123456789")!=s.npos)throw Error("Проверь "+a);
            return std::stoi(s);
        };
        if(a=="--rtmp"){
            o.rtmp=true;
            if(i+1<argc&&!string(argv[i+1]).starts_with("--"))o.ip=next();
        }
        else if(a=="--port")o.port=integer();
        else if(a=="--runs"){o.runs=integer();if(o.runs<1||o.runs>1000)throw Error("Нужно от 1 до 1000 проходов.");}
        else if(a=="--pip")o.pip=true;
        else if(a=="--manual-sender")o.manualSender=true;
        else if(a=="--pip-port")o.pipPort=integer();
        else if(a=="--fast")o.fast=true;
        else if(a=="--live")o.live=true;
        else if(a=="--db"){o.db=true;}
        else if(a=="--countries")o.countries=true;
        else if(a=="--db-path"){
            o.db=true;o.dbFile=next();
            if(o.dbFile.empty())throw Error("Укажи путь к базе.");
        }
        else if(a=="--reserve-gib"){
            reserveSpecified=true;o.reserve=integer();
            if(o.reserve<1)throw Error("Оставь на диске минимум 1 ГиБ.");
        }
        else if(a=="--requests"){
            requestsSpecified=true;o.requests=integer();
            if(o.requests<1)throw Error("Укажи от 1 до 99999 запросов.");
        }
        else if(a=="--no-clan")o.noClan=true;
        else if(a=="--tentative")o.tentative=true;
        else if(a=="--budget-ms"){budgetSpecified=true;o.budget=integer();if(o.budget<100||o.budget>10000)throw Error("Допустимый бюджет от 100 до 10000 мс.");}
        else if(a=="--refresh")o.refresh=true;
        else if(a=="--debug-api")o.trace=true;
        else if(a=="--debug-ocr")o.debug=true;
        else if(a=="--preview")o.preview=true;
        else if(a=="--x11")o.x11=true;
        else if(a=="--airplay")o.airplay=true;
        else if(a=="--me")o.me=inputTag(next());
        else if(a=="--clan-tag")o.clanTag=inputTag(next());
        else if(a=="--mode")o.mode=next();
        else if(a=="--lang")o.lang=next();
        else if(a=="--nick-lang")o.nickLang=next();
        else if(a=="--clan-lang")o.clanLang=next();
        else if(a=="--no-examples")o.noExamples=true;
        else if(a=="--no-nick-model")o.noNickModel=true;
        else if(a=="--video"){o.video=next();o.preview=true;}
        else if(a=="--dump-ocr"){o.dump=next();if(o.dump.empty())throw Error("Укажи папку для фрагментов.");}
        else if(a=="--help"||a=="-h")o.cmd="help";
        else if(a.starts_with("--"))throw Error("Неизвестный параметр "+a);
        else o.args.push_back(a);
    }
    if(o.cmd=="help"||o.cmd=="--help"||o.cmd=="-h"){o.cmd="help";return o;}
    if(!validMode(o.mode))throw Error("Проверь --mode. Доступны auto, classic, pvp и pathoflegend.");
    if(o.countries&&(o.cmd!="db"||o.args.empty()||o.args[0]!="sync"||!o.me.empty()||!o.clanTag.empty()))
        throw Error("--countries используется в db sync без --me и --clan-tag.");
    if(requestsSpecified&&(o.cmd!="db"||o.args.empty()||o.args[0]!="sync"))
        throw Error("--requests доступен только в db sync.");
    if(o.cmd=="db"){
        if(o.live||o.fast||o.refresh||o.rtmp||o.x11||o.airplay||o.pip||o.preview||o.tentative||budgetSpecified||
           o.args.empty())throw Error("Используй db status, db sync, db import или db find без параметров видео.");
        auto& action=o.args[0];
        if(action!="sync"&&(!o.me.empty()||!o.clanTag.empty()))throw Error("Теги можно задать в db sync.");
        if((action=="status"&&o.args.size()==1&&!o.noClan)||
           (action=="sync"&&o.args.size()==1&&!o.noClan)||
           (action=="import"&&o.args.size()==2&&!o.noClan)||
           (action=="find"&&(o.args.size()==2||(o.args.size()==3&&!o.noClan))))return o;
        throw Error("Проверь команду db в ./decklens help");
    }
    if(reserveSpecified&&!o.db)throw Error("--reserve-gib требует --db или команду db.");
    if(o.db&&!o.live)throw Error("--db требует watch или find с --live.");
    if(o.pipPort<1024||o.pipPort>65535||(o.pip&&o.pipPort==o.port))throw Error("Проверь отдельный порт панели --pip-port.");
    if(o.noClan&&(o.cmd!="watch"&&o.cmd!="scan"&&o.cmd!="find"))throw Error("--no-clan доступен в watch, scan и find.");
    if(o.noClan&&(!o.clanTag.empty()||(!o.live&&!o.preview&&o.cmd!="scan")))throw Error("--no-clan требует --live или проверку OCR без --clan-tag.");
    if(!o.live&&(o.tentative||budgetSpecified))throw Error("Укажи --live.");
    if(o.live){
        if((o.cmd!="watch"&&o.cmd!="find")||o.preview||o.fast||o.refresh||!o.dump.empty())
            throw Error("Используй watch или find с --live без --fast, --refresh, --dump-ocr и --preview.");
        o.noExamples=true;
    }
    if(o.cmd=="panel"){
        if(!o.args.empty()||o.x11||o.airplay||!o.video.empty())throw Error("Тест панели — panel --rtmp IP");
        o.pip=true;return o;
    }
    if(o.pip&&(o.cmd!="watch"||o.preview||o.x11||o.airplay))
        throw Error("--pip предназначен для watch --rtmp. Отдельная проверка — panel --rtmp IP.");
    if(o.port<1024||o.port>65535)throw Error("Допустимый порт от 1024 до 65535.");
    if(o.noExamples&&o.cmd=="learn")throw Error("Убери --no-examples при добавлении примера.");
    int sources=o.rtmp+o.airplay+o.x11+!o.video.empty();
    if(sources>1)throw Error("Выбери один источник кадров.");
    if(o.cmd=="learn"&&o.args.size()==2&&sources&&o.video.empty())return o;
    if(o.refresh&&o.cmd!="warm")throw Error("Для обновления используй warm --refresh.");
    if(o.fast&&o.cmd!="watch"&&o.cmd!="find")throw Error("--fast подходит для watch или find.");
    if(o.cmd=="warm"&&!sources&&!o.preview&&o.clanTag.empty()&&!o.args.empty()&&o.args.size()<=2){o.fast=true;return o;}
    if(o.cmd=="calibrate"&&o.args.size()==1&&!sources)return o;
    if(o.cmd=="watch"||o.cmd=="calibrate"){
        if(!sources)o.rtmp=true;
    }else if(sources||o.preview)throw Error("Для проверки потока запусти watch --preview.");
    const map<string,size_t> counts={{"badges",2},{"watch",0},{"calibrate",0},{"reset-layout",0},{"demo",0},{"learn",3},{"languages",0},
        {"setup",0},{"ping",0},{"clans",1},{"recent",2},{"members",1},{"find",o.noClan?1u:2u},{"tag",1},{"scan",1}};
    if(!counts.count(o.cmd)||o.args.size()!=counts.at(o.cmd))throw Error("Проверь команду. Справка — ./decklens help");
    if(o.cmd=="tag"||o.cmd=="members"||o.cmd=="recent")o.args.front()=inputTag(o.args.front());
    return o;
}
static void printOCR(const Reading& r){
    cout<<"OCR · "<<(r.replay?"повтор":"бой")<<" · «"<<r.name<<"» / «"<<(r.nameOnly?"без строки клана":r.clan)<<"»  "<<timer(r.seconds)
        <<"  · "<<r.nickModel<<" / "<<r.clanModel;
    if(r.nickModel!="образец")cout<<" · оценки "<<r.nc<<"/"<<r.cc;
    cout<<std::endl;
}
static History example(){
    auto log=Json::array();
    for(int k=0;k<10;++k){
        Json b=Json::object(),p=Json::object(),cards=Json::array(),team=Json::array();
        vector<string> names={"Hog Rider","Musketeer","Ice Golem","Ice Spirit",
                              "Fireball","Skeletons","Cannon","The Log"};
        if(k>=8)names[0]="Knight";
        for(int i=0;i<8;++i){
            auto c=Json::object();
            if(i==1)c.put("evolutionLevel",Json::num(2));
            if(i==3||i==5)c.put("evolutionLevel",Json::num(1));
            c.put("id",Json::num(k>=8&&i==0?9:i+1));c.put("name",Json::str(names[i]));cards.push(c);
        }
        p.put("cards",cards);p.put("tag",Json::str("#DEMO"));team.push(p);
        b.put("type",Json::str("PvP"));b.put("team",team);b.put("opponent",Json::parse("[{}]"));
        log.push(b);
    }
    return summarize(log,"#DEMO","auto");
}
static void printBadges(const vector<int>& ids){
    cout<<"Эмблема · ";
    if(ids.empty())cout<<"нет уверенного совпадения";
    else for(size_t i=0;i<ids.size();++i)cout<<(i?", ":"")<<ids[i];
    cout<<std::endl;
}
static void scan(const Options& o){
    bool demo=o.cmd=="demo";
    auto file=demo?fs::canonical("/proc/self/exe").parent_path()/"tests/frame.png":fs::path(o.args[0]);
    auto frame=still(file);
    auto boxes=demo?optional<Layout>{}:layout();
    Options config=o;
    if(demo&&o.lang=="auto")config.lang="eng";
    Vision vision(config);
    if(o.debug&&!demo)vision.badges.loadLocal();
    cout<<"DeckLens "<<version<<" · OCR "<<vision.language<<" · "<<frame.w<<"×"<<frame.h<<" · без сети\n";
    if(demo)cout<<"Вымышленный пример.\n";
    Tracker tracker;
    optional<Query> q;
    optional<Reading> any;
    for(int k=0;k<3;++k){
        auto r=vision.read(frame,k,boxes);
        if(!r){if(!demo)cout<<vision.reason<<'\n';continue;}
        if(!demo||k==0)printOCR(*r);
        if(o.debug&&!demo&&!vision.badges.empty())printBadges(vision.badgeRanks);
        if(!any)any=*r;
        q=tracker.add(*r,k*.25);
    }
    if(o.runs){
        vector<double> times;
        for(int i=0;i<o.runs&&!stop;++i){
            auto start=now();vision.read(frame,i%3,boxes);times.push_back((now()-start)*1000);
        }
        if(!times.empty()){
            std::sort(times.begin(),times.end());
            cout<<std::fixed<<std::setprecision(1)<<"OCR без декодирования · "<<times.size()
                <<" проходов · медиана "<<(times[times.size()/2]+times[(times.size()-1)/2])/2<<" мс · среднее "
                <<std::accumulate(times.begin(),times.end(),0.)/times.size()<<" мс\n";
        }
    }
    if(!any)throw Error(vision.reason);
    if(q&&!q->name.empty())cout<<"Распознано «"<<q->name<<"» / «"<<(q->clan.empty()?"без строки клана":q->clan)<<"»  "<<timer(any->seconds)<<'\n';
    else cout<<"Проверь варианты выше. Нет устойчивой пары.\n";
    if(demo){
        auto h=example();
        if(!q||fold(q->name)!="nova"||fold(q->clan)!="north star"||any->seconds!=179||h.count!=8)
            throw Error("Демо не совпало с контрольным кадром.");
        cout<<h.message(q->name)<<'\n';
    }
}
static Image capture(const Options& o){
    Image frame;
    bool armed=false;
    frames(o,[&](const Image& input){
        if(!armed){
            cout<<"Когда на экране видны ник, клан и таймер, нажми Enter… "<<std::flush;
            string v;
            if(!std::getline(std::cin,v))throw Error("Захват отменён.");
            armed=true;return true;
        }
        frame=input;return false;
    });
    if(frame.rgb.empty())throw Error("Кадр не получен.");
    return frame;
}
static void calibrate(const Options& o){
    Image frame=o.args.empty()?capture(o):still(o.args[0]);
    if(stop)return;
    auto b=selectBoxes(topBand(frame));
    Vision vision(o);
    for(int k=0;k<3;++k){
        auto r=vision.read(frame,k,b);
        if(!r||r->name.empty())continue;
        if(r->replay)throw Error("В повторе области определяются по ленте. Для ручной настройки нужен обычный бой.");
        printOCR(*r);
        saveLayout(b);
        cout<<"Области сохранены.\n";return;
    }
    throw Error("Три области не удалось прочитать. Настройки не изменены.");
}
struct Answer {Player player;History history;int cacheAge=-1;};
static Answer fetchAnswer(Api& api,const Player& p,const Options& o,FastIndex* idx){
    if(idx&&!o.refresh)if(auto h=idx->deck(p.tag,o.mode))return {p,h->h,h->age};
    auto h=api.report(p.tag);
    if(idx){
        try{idx->storeDeck(p.tag,o.mode,h);}
        catch(const Error& e){cerr<<"Не удалось сохранить статистику — "<<e.what()<<'\n';}
    }
    return {p,std::move(h),-1};
}
static string display(const Answer& result,double start=0){
    auto& p=result.player;auto& h=result.history;
    string title=(p.approximate?"≈ ":"")+p.name;
    auto msg=h.message(title);
    if(result.cacheAge>=0)msg+="\nСтатистика из кэша · возраст "+to_string(result.cacheAge)+" с";
    cout<<'\n'<<msg<<"\n"<<p.tag;
    if(!p.clan.empty())cout<<" · клан «"<<p.clan<<"»";
    if(!h.last.empty())cout<<" · последнее появление в выборке (UTC) — "<<h.last;
    cout<<std::endl;
    if(start>0)cout<<"От первого читаемого кадра на ПК до вывода — "
                   <<std::lround(1000*(now()-start))<<" мс."<<std::endl;
    return msg;
}
static void runLive(const Options& o,const Query& q,const vector<int>& ranks,
                    const Settings& settings,Panel* panel,double start,PlayerCatalog* catalog,LiveRetry* retry=nullptr){
    double deadline=start+o.budget*.001;
    auto batch=[&](const vector<string>& paths,double until,const OnReply& receiver,PriorityRequest& urgent){
        gameBatch(settings.key,paths,until,receiver,o.trace,&urgent);
    };
    bool published=false;
    auto render=[&](const LiveResult& answer){
        if(now()>=deadline)throw Miss("Лимит времени исчерпан.");
        if(panel)panel->show(answer.player,answer.h,answer.cacheAge,
                             answer.partial?PanelView::Tentative:PanelView::Live);
        if(!published){
            if(q.requiredBadge)cout<<"Уточнение OCR · «"<<q.clan<<"» → «"<<answer.player.clan
                <<"» · ник «"<<answer.player.name<<"» · эмблема "<<q.requiredBadge<<std::endl;
            if(!answer.source.empty())
                cout<<(answer.partial?"НЕ ПРОВЕРЕНО · ":"")<<answer.source<<std::endl;
            else if(answer.partial)
                cout<<"НЕ ПРОВЕРЕНО · прочитано составов "<<answer.checked<<" из как минимум "<<answer.total
                    <<". Возможен одноимённый игрок."<<std::endl;
            display({answer.player,answer.h,answer.cacheAge},o.cmd=="watch"?start:0);
            if(o.cmd=="find")cout<<"Время поиска — "<<std::lround((now()-start)*1000)<<" мс."<<std::endl;
        }else cout<<"Составы проверены. Совпадение одно."<<std::endl;
        published=true;
    };
    try{
        auto answer=lookupLive(o,q,ranks,deadline,[&](const string& path,double until){
            string body;
            gameBatch(settings.key,{path},until,[&](size_t,const string& bytes){body=bytes;return false;},o.trace);
            return body;
        },batch,render,retry,catalog);
        if(!published||!answer.partial)render(answer);
        if(catalog)catalog->flush();
    }catch(const Error&){
        if(published)cout<<"Предварительный прогноз отозван."<<std::endl;
        if(catalog&&!retry)catalog->flush();
        throw;
    }
}
static void watch(const Options& o,Api& api,const Settings& settings,FastIndex* idx,PlayerCatalog* catalog){
    auto boxes=layout();
    Vision vision(o);
    cout<<"DeckLens "<<version<<" · OCR "<<vision.language<<". Выход — Ctrl+C.\n";
    if(o.preview)cout<<"Только проверка OCR. Запросов в Clash Royale и Telegram не будет.\n";
    if(o.live){
        cout<<"Прямой поиск · "<<o.budget<<" мс от первого читаемого кадра · "
            <<(catalog?"с локальной базой":"без базы")<<" · без Telegram.\n";
        if(o.tentative)cout<<"Разрешён предварительный прогноз при неполной проверке составов.\n";
    }
    if(o.live||o.debug){
        try{auto n=vision.badges.loadLocal();
            if(n)cout<<"Шаблонов общих эмблем — "<<n<<".\n";
            else cout<<"Поиск без эмблем. Дополнительно доступен ./prepare-badges.sh\n";
        }catch(const Error& e){cerr<<e.what()<<" Продолжаю без эмблем.\n";}
    }
    if(idx)cout<<"Быстрый режим · загружено игроков — "<<idx->preload()<<". Прогноз по истории боёв.\n";
    if(boxes)cout<<"Использую калибровку обычного боя. Сброс — ./decklens reset-layout\n";
    std::unique_ptr<Panel> panel;
    if(o.pip)panel=std::make_unique<Panel>(o);
    Tracker tracker;
    PairGate gate;
    BadgeVotes votes;
    LiveAttempts live;
    auto& retry=live.retry;
    FrameTap newest;
    int index=0,previous=-1,attempts=0,round=0,pendingRound=0,passes=0;
    bool done=false,replay=false;
    set<string> tried;
    double last=-1000,cooldown=-1000,hint=-1000,first=0,lastLabel=-1000;
    std::future<Answer> pending;
    string pendingKey;
    auto deliver=[&](const Answer& a){
        if(panel)panel->show(a.player,a.history,a.cacheAge);
        auto text=display(a,o.fast?first:0);
        done=true;
        if(!settings.bot.empty()&&settings.chat){
            try{settings.notify(text);}catch(const Error& e){cerr<<e.what()<<std::endl;}
        }
    };
    auto finish=[&]{
        if(!pending.valid()||pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        if(pendingRound!=round||done){try{pending.get();}catch(const std::exception&){}return;}
        try{deliver(pending.get());}
        catch(const NeedName& e){--attempts;cout<<e.what()<<std::endl;}
        catch(const Miss& e){cout<<e.what()<<std::endl;}
        catch(const Error& e){
            if(!stop)cerr<<e.what()<<std::endl;
            cooldown=now()+15;tried.erase(pendingKey);
        }
        if(attempts==5&&!done)cout<<"Лимит попыток. Уточни тег или проверь индекс.\n";
    };
    auto noLiveResult=[&](string reason){
        if(reason.empty())reason=live.reason.empty()?"Нет устойчивого чтения":live.reason;
        done=true;
        live={};
        if(panel)panel->clear(true);
        if(!stop)cout<<"Нет прогноза · "<<reason<<" ("<<std::lround((now()-first)*1000)<<" мс)."<<std::endl;
        if(catalog)catalog->flush();
    };
    auto gap=[&]{
        if(last<0)return;
        if(panel)panel->clear();
        if(catalog)catalog->flush();
        ++round;done=false;previous=-1;passes=0;last=lastLabel=-1000;
        tracker.clear();gate.reset();votes.reset();live={};
    };
    frames(o,[&](const Image& frame){
        double stamp=o.video.empty()?(frame.received>0?frame.received:now()):index*.25;
        if(stamp-lastLabel>3)passes=0;
        vision.useBadges=!done||o.debug||stamp-last>3;
        auto raw=vision.read(frame,index++%3,boxes,(o.fast||o.live)&&passes<2);
        if(vision.labelsSeen){lastLabel=stamp;++passes;}
        if(!raw){
            gate.reset();
            if(stamp-last<2)finish();
            if(o.live&&!done&&last>=0&&now()-first>=o.budget*.001)noLiveResult({});
            if(stamp-last>8&&(panel||idx||o.live)&&(!o.live||done))gap();
            if(stamp-hint>7){cout<<vision.reason<<std::endl;hint=stamp;}
            return true;
        }
        auto& r=*raw;
        if(o.debug)printOCR(r);
        if(stamp-last>20||r.replay!=replay||r.seconds>previous+20){
            tracker.clear();gate.reset();votes.reset();live={};done=false;attempts=0;tried.clear();cooldown=-1000;
            ++round;first=stamp;
            if(panel)panel->clear();
        }
        last=stamp;previous=r.seconds;replay=r.replay;
        if(!vision.badges.empty()&&vision.useBadges){
            votes.add(r.clan,vision.badgeRanks,stamp);
            if(o.debug)printBadges(votes.best(r.clan));
        }
        finish();
        if(done||stop)return true;
        auto q=tracker.add(r,stamp,!o.me.empty()&&o.clanTag.empty()&&r.replay);
        if(o.live){
            if(now()-first>=o.budget*.001){
                noLiveResult({});
                return true;
            }
            q=gate.select(r,stamp,std::move(q),retry.players.empty());
            q=live.select(std::move(q),tracker,votes,r,o);
            if(!q)return true;
            bool recheck=!retry.players.empty()||retry.journalOnly;
            if(o.trace&&q->requiredBadge)cout<<"Сверяю повторяющиеся варианты ника и эмблему "<<q->requiredBadge<<"."<<std::endl;
            else if(o.trace&&!recheck)cout<<"До поиска · "<<std::lround((now()-first)*1000)
                <<" мс · чтений ника "<<(q->names.empty()?size_t(2):q->names.size())<<(q->clan.empty()?" · нет строки клана":"")<<std::endl;
            if(!recheck&&!q->requiredBadge)retry.refresh=[&,clan=clanKey(q->clan)]()->optional<Query>{
                if(!newest)return {};
                auto next=newest();
                if(!next)return {};
                vision.useBadges=false;
                auto reading=vision.read(*next,index++%3,boxes,true);
                if(!reading)return {};
                auto& v=*reading;
                if(v.replay!=replay||v.seconds>previous+20)
                    throw Miss("Смена боя во время поиска.");
                if(v.clan.empty())return {};
                if(o.debug)printOCR(v);
                const bool changed=clanKey(v.clan)!=clan;
                const bool confirmed=gate.add(v,next->received);
                if(changed&&!confirmed)return {};
                auto updated=changed?optional<Query>{}:tracker.add(v,next->received);
                if(confirmed){
                    Query exact;exact.name=v.name;exact.clan=v.clan;exact.replay=v.replay;
                    if(updated&&nickKey(updated->name)==nickKey(v.name))exact.names=updated->names;
                    return exact;
                }
                return updated;
            };
            done=true;
            try{
                runLive(o,*q,votes.best(q->clan),settings,panel.get(),first,catalog,&retry);
                live={};
            }catch(const NeedLabels& e){
                live.reason=e.what();
                cout<<live.reason<<" Жду другое чтение в пределах лимита."<<std::endl;
                done=false;
            }catch(const NeedName& e){
                if(q->requiredBadge){
                    if(o.trace)cout<<e.what()<<std::endl;
                    live.reason=e.what();
                    done=false;
                    return !stop;
                }
                if(!recheck)cout<<e.what()<<std::endl;
                live.reason=retry.journal?"Ник не подтверждён по журналу и доступным составам":
                                          "Ник не совпал с уже полученными составами";
                done=false;
            }catch(const Error& e){noLiveResult(e.what());}
            return !stop;
        }
        bool quick=idx&&o.clanTag.empty()&&(!r.replay||o.me.empty())&&gate.add(r,stamp);
        if(quick&&(!pending.valid()||pendingRound!=round)&&stamp>=cooldown&&attempts<5){
            if(auto group=idx->get(r.clan)){
                try{
                    if(auto hit=group->exact(r.name)){
                        hit->approximate|=fold(hit->clan)!=fold(r.clan);
                        if(auto cached=idx->deck(hit->tag,o.mode)){
                            deliver({*hit,cached->h,cached->age});return true;
                        }
                        Query confirmed;confirmed.name=r.name;confirmed.clan=r.clan;confirmed.replay=r.replay;
                        q=std::move(confirmed);
                    }
                }catch(const Ambiguous&){ /* Normal path reports ambiguous identities. */ }
            }
        }
        if(!q){
            if(stamp-hint>7){cout<<"Сверяю ник и клан по кадрам…"<<std::endl;hint=stamp;}
            return true;
        }
        if(pending.valid()||stamp<cooldown||attempts>=5)return true;
        set<string> unique;
        for(auto& n:q->names)unique.insert(fold(n));
        for(auto& c:q->alternatives)unique.insert("+"+fold(c));
        string key=fold(q->name)+"|"+fold(q->clan);
        for(auto& s:unique)key+="|"+s;
        if(!tried.insert(key).second)return true;
        if(q->name.empty())cout<<"Клан «"<<q->clan<<"» · чтений ника "<<q->names.size()<<". Ник пока нестабилен.\n";
        else cout<<(o.preview?"Распознано":"Поиск")<<" «"<<q->name<<"» / «"<<(q->clan.empty()?"без строки клана":q->clan)<<"»  "<<timer(r.seconds)<<'\n';
        cout<<std::flush;
        cooldown=stamp+3;
        if(o.preview){if(!q->name.empty())done=true;return true;}
        ++attempts;
        auto search=[&,request=*q](){
            auto p=api.resolve(request);
            return fetchAnswer(api,p,o,idx);
        };
        if(idx){
            pendingRound=round;pendingKey=key;
            pending=std::async(std::launch::async,std::move(search));
        }else{
            try{deliver(search());}
            catch(const NeedName& e){--attempts;cout<<e.what()<<std::endl;}
            catch(const Miss& e){cout<<e.what()<<std::endl;}
            catch(const Error& e){
                if(!stop)cerr<<e.what()<<std::endl;
                cooldown=now()+15;tried.erase(key);
            }
            if(attempts==5&&!done)cout<<"Лимит попыток в этом бою. Проверь ./decklens clans или укажи --clan-tag.\n";
        }
        return !stop;
    },gap,[&](){
        if(!o.live||done||last<0)return 0.;
        auto until=first+o.budget*.001;
        if(now()<until)return until;
        noLiveResult({});
        return 0.;
    },o.live?&newest:nullptr);
}
static void run(const Options& o){
    if(o.cmd=="help")return help();
    if(o.cmd=="db")return databaseCommand(o);
    if(o.cmd=="languages")return listLanguages();
    if(o.cmd=="badges"){
        Badges data;
        auto n=data.build(o.args[0],o.args[1]);
        cout<<"Подготовлено эмблем — "<<n<<" · badgeprints.json"<<std::endl;
        return;
    }
    if(o.cmd=="learn"){
        Options config=o;
        config.lang="eng";config.nickLang.clear();config.clanLang.clear();
        Vision v(config);
        if(o.args.size()==3)v.learn(still(o.args[0]),o.args[1],o.args[2],layout());
        else v.learn(capture(o),o.args[0],o.args[1],layout());
        return;
    }
    if(o.cmd=="reset-layout"){
        fs::remove(home()/"layout.json");cout<<"Включён автоматический выбор областей.\n";return;
    }
    if(o.cmd=="scan"||o.cmd=="demo")return scan(o);
    if(o.cmd=="calibrate")return calibrate(o);
    if(!o.preview)init_network();
    if(o.cmd=="panel"){
        Panel panel(o);
        panel.show({"Nova","#DEMO","North Star"},example(),-1,PanelView::Demo);
        cout<<"Демо панели · выход Ctrl+C."<<std::endl;
        while(!stop)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        return;
    }
    if(o.cmd=="setup")return setup();
    auto settings=o.preview?Settings{}:Settings::read();
    std::unique_ptr<PlayerStore> store;
    std::unique_ptr<PlayerCatalog> catalog;
    if(o.db){
        try{
            auto config=storeConfig(o);
            store=std::make_unique<PlayerStore>(config);
            catalog=std::make_unique<PlayerCatalog>(*store);
            cout<<"Локальная база — "<<config.file.string()<<" · резерв "<<o.reserve<<" ГиБ.\n";
        }catch(const Error& e){cerr<<e.what()<<" Продолжаю поиск без базы.\n";}
    }
    std::unique_ptr<FastIndex> idx;
    if(o.fast&&!o.preview)idx=std::make_unique<FastIndex>();
    Api api(o,[&](const string& path){return get_game(settings.key,path);},idx.get());
    if(o.cmd=="warm"){
        auto s=api.warm(o.args[0]);
        cout<<"Индекс «"<<o.args[0]<<"» · кланов "<<s->clanCount<<" · игроков "<<s->players.size()<<std::endl;
        if(o.args.size()==2){
            auto p=s->exact(o.args[1]);
            if(!p)throw Miss("Индекс готов. Точного совпадения ника нет. Для обновления укажи --refresh.");
            display(fetchAnswer(api,*p,o,idx.get()));
        }
        return;
    }
    if(o.cmd=="watch")return watch(o,api,settings,idx.get(),catalog.get());
    if(o.cmd=="ping"){
        settings.notify("Тест · "+example().message("Nova"));cout<<"Telegram принял сообщение.\n";return;
    }
    auto& a=o.args[0];
    if(o.cmd=="recent"){
        auto rows=api.encounters(a,o.args[1]);
        if(rows.empty())throw Miss("В доступном журнале нет боёв 1 на 1 против этого клана. Проверь тег игрока и название.");
        cout<<"Завершённых боёв 1 на 1 с этим кланом — "<<rows.size()<<'\n';
        for(auto& row:rows)cout<<'\n'<<row.description()<<'\n';
    }else if(o.cmd=="clans"){
        auto list=api.clans(a);
        for(auto& c:list)cout<<c.tag<<"  "<<c.name<<(o.trace?hexpoints(c.name):"")<<'\n';
        cout<<"Подходящих кланов — "<<list.size()<<'\n';
    }else if(o.cmd=="members"){
        for(auto& p:api.roster({Clan{"",tag(a)}}))cout<<p.tag<<"  "<<p.name<<'\n';
    }else if(o.cmd=="tag")display(fetchAnswer(api,{tag(a),tag(a),""},o,idx.get()));
    else if(o.cmd=="find"){
        Query q;q.name=clean(a);q.clan=o.noClan?"":clean(o.args[1]);q.manual=true;
        if(q.name.empty())throw Error("Нужен ник.");
        if(o.live)return runLive(o,q,{},settings,nullptr,now(),catalog.get());
        display(fetchAnswer(api,api.resolve(q),o,idx.get()));
    }
}
}
int main(int argc,char** argv){
    static_assert(std::atomic<bool>::is_always_lock_free);
    struct sigaction action{};
    action.sa_handler=[](int){dl::stop.store(true);};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT,&action,nullptr);sigaction(SIGTERM,&action,nullptr);
    signal(SIGPIPE,SIG_IGN);
    umask(0077);
    try{dl::run(dl::parse(argc,argv));}
    catch(const std::exception& e){
        if(!dl::stop){std::cerr<<"DeckLens — "<<e.what()<<std::endl;return 1;}
    }
    if(dl::stop)std::cout<<"\nОстановлено.\n";
}
