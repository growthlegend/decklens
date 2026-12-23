#include "index.hpp"
#include "live.hpp"
#include <random>
#include "vision.hpp"
#include <unistd.h>
using namespace dl;
static int checks=0;
static void check(bool result,const char* text){
    if(!result)throw Error(text);
    ++checks;
}
template<class E,class F> void raises(F fn,const char* name){
    try{fn();}
    catch(const E&){++checks;return;}
    throw Error(name);
}
static void normalization(){
    check(clean("   <c12>A</c>  B​ ")=="A B","spaces and game tags");
    check(fold("ЗвЁзды")==fold("звёзды"),"Cyrillic case");
    check(fold("АВС123")!=fold("ABC123"),"distinct code points");
    check(visual("АВС123")==visual("ABC123"),"visual match");
    check(spellings("АВС123")==vector<string>{"АВС123","ABC123"},"all Cyrillic");
    check(spellings("ABC123")==vector<string>{"ABC123","АВС123"},"all Latin");
    check(spellings("North Star").size()==1,"no mixed-script expansion");
    check(spellings("Mеga")[1]=="Mega","mixed script");
    check(url(" #&+Я")=="%20%23%26%2B%D0%AF","UTF-8 encoding");
    check(tag(" #Abc ")=="#ABC","player tag");
    raises<Error>([]{tag("#abc/xx");},"invalid tag");
}
static void lookup(){
    vector<string> calls;
    Api api({},[&](const string& path)->string{
        calls.push_back(path);
        if(path=="/clans?name=%D0%90%D0%92%D0%A1123&limit=50")return R"({"items":[]})";
        if(path=="/clans?name=ABC123&limit=50")return R"({"items":[{"name":"ABC123!", "tag":"#ABC"}],"paging":{"cursors":{"after":"p+/="}}})";
        if(path.ends_with("&after=p%2B%2F%3D"))return R"({"items":[{"name":"ABC123", "tag":"#ABC"}]})";
        if(path=="/clans/%23ABC/members")return R"({"items":[{"name":"Pilot", "tag":"#123"}]})";
        throw Error("unexpected query "+path);
    });
    Query q;q.clan="АВС123";q.name="pilot";q.manual=true;
    auto p=api.resolve(q);
    check(p.name=="Pilot"&&p.tag=="#123"&&p.approximate,"full search and roster");
    check(calls.size()==4,"deduplicate tags");
    api.resolve(q);
    check(calls.size()==4,"cache");
    q.name="Pilo";
    raises<Miss>([&]{api.resolve(q);},"manual fuzzy match");
    q.name="";q.manual=false;q.names={"| u [ь/","B 2 N |","u oK"};
    raises<Miss>([&]{api.resolve(q);},"garbage nickname");
    Api dual({},[](const string& s)->string{
        if(s.starts_with("/clans?name=%"))return R"({"items":[{"name":"АВС123","tag":"#AAA"}]})";
        if(s.starts_with("/clans?name=A"))return R"({"items":[{"name":"ABC123","tag":"#BBB"}]})";
        if(s.starts_with("/clans/%23AAA"))return R"({"items":[{"name":"Pilot","tag":"#122"}]})";
        return R"({"items":[{"name":"Pilot","tag":"#123"}]})";
    });
    q.name="Pilot";
    raises<Ambiguous>([&]{dual.resolve(q);},"duplicate nickname across scripts");
    Api fail({},[](const string&)->string{throw Error("HTTP 403");});
    try{fail.clans("Example");throw Error("expected error");}
    catch(const Error& e){check(string(e.what())=="HTTP 403","error not reported as absence");}
    Api cyclic({},[](const string&){return R"({"items":[],"paging":{"cursors":{"after":"x"}}})";});
    raises<Ambiguous>([&]{cyclic.clans("North");},"cyclic paging");
    int step=0;
    auto overflow=[&](const string&)->string{
        return R"({"items":[{"name":"North","tag":"#ABC"}],"paging":{"cursors":{"after":")"+
               to_string(++step)+R"("}}})";
    };
    Api truncated({},overflow);
    raises<Ambiguous>([&]{truncated.clans("North");},"incomplete result must not identify a player");
    Options diagnostic;diagnostic.cmd="clans";
    Api visible(diagnostic,overflow);
    check(visible.clans("North").size()==1,"diagnostics retain partial tags");
    Api empty({},[](const string&){return R"({"items":[]})";});
    raises<Miss>([&]{empty.clans("North");},"empty result");
    Api spaced({},[](const string& s)->string{
        if(s.starts_with("/clans?name=North%20Star&"))return R"({"items":[{"name":"North Star","tag":"#XXX"}]})";
        throw Error("wrong spaces");
    });
    check(spaced.clans("North Star").size()==1,"spaces");
    Options o;o.clanTag="#AAA";
    Api direct(o,[](const string& s)->string{
        if(s=="/clans/%23AAA")return R"({"name":"North Star","tag":"#AAA"})";
        throw Error("wrong path");
    });
    check(direct.clans("wrong").at(0).name=="North Star","direct tag");
    raises<Ambiguous>([&]{direct.roster(vector<Clan>(129));},"roster bound");
}
static void matching(){
    Tracker t;
    check(!t.add({"LyNnx moon","Sky Lights",177,true},0),"frame 1");
    check(!t.add({"Other","Wrong",177,true},.25),"frame 2");
    check(!t.add({"LyNnnx mvoon","Sky Lights",176,true},.5),"no stable name");
    auto q=t.add({"lynNx mooon","Sky Lights",176,true},.75);
    check(q&&q->names.size()==3&&q->name.empty(),"three noisy readings");
    vector<Player> players={{"Lynx Moon","#ABC","Sky Lights"}};
    for(int k=0;k<49;++k)players.push_back({"Unrelated"+to_string(k),"#X"+to_string(10+k),"Sky Lights"});
    auto p=choose(players,*q);
    check(p&&p->tag=="#ABC"&&p->approximate,"roster scoring");
    players.push_back({"Lynx moons","#BBB","Sky Lights"});
    raises<Ambiguous>([&]{choose(players,*q);},"close competitor");
    check(!t.add({"Alien","New Clan",176,true},1),"scene change");
    check(!t.add({"Alien","New Clan",176,false},1.3),"layout change");
    check(!t.add({"Alien","New Clan",176,false},10),"session timeout");
    t.clear();
    t.add({"Pilot","North Star",168},0);
    t.add({"Pilot","North Star",167},1);
    q=t.add({"Pilot","North Scar",166},2);
    check(q&&q->name=="Pilot"&&q->alternatives.size()==1,"preserve edit candidate");
    Api alternate({},[](const string& path)->string{
        if(path.starts_with("/clans?name=North%20Scar&"))return R"({"items":[{"name":"North Scar","tag":"#ABC"}]})";
        if(path=="/clans/%23ABC/members")return R"({"items":[{"name":"Pilot","tag":"#BCD"}]})";
        return R"({"items":[]})";
    });
    check(alternate.resolve(*q).tag=="#BCD","alternate clan requires exact nickname");
    Options o;o.me="#MYTAG";
    Api recent(o,[](const string& path)->string{
        if(!path.ends_with("/battlelog"))throw Error("should have used history");
        return R"([{"team":[{"tag":"#MYTAG"}],"opponent":[{"name":"Pilot","tag":"#BCD","clan":{"name":"North Star"}}]}])";
    });
    q->replay=true;
    check(recent.resolve(*q).tag=="#BCD","recent opponents");
}
static void statistics(){
    auto log=Json::array();
    for(int i=0;i<14;++i){
        auto e=Json::parse(R"({"team":[{"tag":"#DEM","cards":[]}],"opponent":[{}]})");
        e.put("type",Json::str(i==13?"PvP":"pathOfLegend"));
        e.put("battleTime",Json::str(to_string(100+i)));
        auto cards=e["team"].at(0)["cards"];
        for(int j=0;j<8;++j){
            auto c=Json::object();c.put("name",Json::str("Card"));
            c.put("id",Json::num(1+(j+i)%8+8*(i%3==0)));cards.push(c);
        }
        log.push(e);
    }
    auto h=summarize(log,"#DEM","auto");
    check(h.total==1&&h.mode=="Кубки","select recent mode");
    h=summarize(log,"#DEM","pathoflegend");
    check(h.total==10&&h.count==6&&h.last=="111","most common deck, no ordering");
    raises<Miss>([&]{summarize(log,"#OTHER","auto");},"other player");
}
static void files(){
    char path[]="/tmp/decklens-test-XXXXXX";
    if(!mkdtemp(path))throw Error("mkdtemp");
    setenv("XDG_CONFIG_HOME",path,1);
    Settings{"example","dummy",42}.write();
    auto config=Settings::read();
    check(config.key=="example"&&config.chat==42&&config.bot=="dummy","settings compatibility");
    Layout boxes{{{50,66,130,35},{50,105,240,30},{700,85,99,36}}};
    saveLayout(boxes);
    check(layout().value()[2].x==700,"layout compatibility");
    fs::remove_all(path);
}
static void commonClan(){
    std::atomic<int> requests{0};
    Api api({},[&](const string& path)->string{
        if(path.starts_with("/clans?name=%"))return R"({"items":[]})";
        if(path.starts_with("/clans?name=ABC123&")){
            auto pos=path.find("&after=");
            int begin=pos==string::npos?0:std::stoi(path.substr(pos+7));
            auto page=Json::object(),items=Json::array();
            for(int i=begin;i<min(119,begin+50);++i){
                auto c=Json::object();
                string title=i<70?(i%2?"Abc123":"abc123"):(i==70?"abc123×+÷=-":"abc123 Clan");
                c.put("name",Json::str(title));
                c.put("tag",Json::str("#C"+to_string(100+i)));
                items.push(c);
            }
            page.put("items",items);
            if(begin+50<119){
                auto cursor=Json::object(),paging=Json::object();
                cursor.put("after",Json::str(to_string(begin+50)));
                paging.put("cursors",cursor);page.put("paging",paging);
            }
            return page.dump();
        }
        if(!path.ends_with("/members"))throw Error("unexpected lookup");
        ++requests;
        if(path=="/clans/%23C169/members")
            return R"({"items":[{"name":"Target","tag":"#XYZ"},{"name":"Twin","tag":"#END"}]})";
        if(path=="/clans/%23C100/members")
            return R"({"items":[{"name":"Twin","tag":"#BEG"}]})";
        return R"({"items":[]})";
    });
    check(api.clans("АВС123").size()==70,"119 rows, punctuation is significant");
    Query q;q.clan="АВС123";q.names={"| u [ь/", "B 2 N |","u oK"};q.replay=true;
    raises<NeedName>([&]{api.resolve(q);},"noisy nick on common clan");
    check(requests==0,"skip speculative roster scan");
    q.name="Target";q.names={q.name,q.name,q.name};
    check(api.resolve(q).tag=="#XYZ"&&requests==70,"player in last of 70 clans");
    q.name="Twin";
    raises<Ambiguous>([&]{api.resolve(q);},"duplicate between first and last");
    check(requests==70,"repeated search served by cache");
}
static void loggedReplay(){
    Options o;o.me="#OWN";
    int calls=0;
    Api api(o,[&](const string& path)->string{
        ++calls;
        if(path!="/players/%23OWN/battlelog")throw Error("unexpected request in replay");
        return R"([
          {"battleTime":"20261220T104001.000Z","team":[{"tag":"#OWN"}],"opponent":[
            {"tag":"#XYZ","name":"Pilot","clan":{"name":"abc123","tag":"#C169"},"cards":[
            {"name":"Hog Rider"},{"name":"Musketeer"},{"name":"Fireball"},{"name":"Skeletons"},
            {"name":"The Log"},{"name":"Ice Spirit"},{"name":"Cannon"},{"name":"Ice Golem"}]}]},
          {"battleTime":"20261220T104501.000Z","team":[{"tag":"#OWN"}],"opponent":[
            {"tag":"#XYZ","name":"Pilot","clan":{"name":"abc123","tag":"#C169"}}]},
          {"team":[{"tag":"#OTHER"}],"opponent":[{"tag":"#YYY","name":"Other","clan":{"name":"ABC123"}}]},
          {"team":[{"tag":"#OWN"}],"opponent":[{"tag":"#BAD","name":"Other","clan":{"name":"ABC123×+÷=-"}}]}
        ])";
    });
    auto rows=api.encounters("OWN","АВС123");
    check(rows.size()==2&&rows[1].clanTag=="#C169","individual battles with clan tag");
    check(rows[0].cards.empty()&&rows[1].cards.size()==8,"only cards reported by API");
    check(rows[1].description().find("10:40:01 UTC")!=string::npos&&
          rows[1].description().find("Хог")!=string::npos,"date and deck");
    Tracker t;
    t.add({"","АВС123",177,true},0,true);
    t.add({"","АВС123",176,true},1,true);
    auto q=t.add({"","АВС123",175,true},2,true);
    check(q&&q->name.empty(),"unreadable nickname with known owner");
    raises<NeedName>([&]{api.resolve(*q);},"no automatic decision from clan only");
    q->name="Pilot";
    check(api.resolve(*q).tag=="#XYZ"&&calls==1,"one battle log query, no rosters");
}
static void multilingual(){
    set<string> codes;
    for(auto& [code,name]:gameLanguages())codes.insert(code);
    check(codes.size()==21,"language list");
    for(auto& mode:{"auto","all"}){
        set<string> passed;
        for(auto& group:languageGroups(codes,mode)){
            size_t begin=0;
            while(begin<group.size()){
                auto pos=group.find('+',begin);
                passed.insert(group.substr(begin,pos-begin));
                if(pos==string::npos)break;
                begin=pos+1;
            }
        }
        check(passed==codes,"all language groups");
    }
    check(languageGroups({"eng","rus","tha"},"auto")==vector<string>{"eng+rus","tha"},"installed models");
    check(languageGroups(codes,"jpn+eng")==vector<string>{"jpn+eng"},"manual language group");
    raises<Error>([&]{languageGroups({"eng"},"all");},"missing models");
    raises<Error>([&]{languageGroups(codes,"zxx");},"unknown model");
    raises<Error>([&]{languageGroups(codes,"../eng");},"invalid model path");
    vector<string> names={"King","الملوك","IJsvogel","Tähti","Étoile","König","Pelangi","Città","騎士団",
        "서울성","Perwira","Snøfall","می‌خواهم","Coração","Молния","骑士团","Señor","ราชันย์",
        "騎士團","İstanbul","Chiến binh","👩‍💻⚡️","王者✨","‧₊˚✧","🏳️‍🌈","★","🏆🔥","किरण"};
    for(auto& name:names){
        check(clean(name)==name&&Json::parse(Json::str(name).dump()).text()==name,"Unicode round trip");
        Tracker t;
        optional<Query> q;
        for(int i=0;i<3;++i)q=t.add({name,"東京☆龍",157-i,true},double(i));
        check(q&&q->name==name&&q->clan=="東京☆龍","Unicode tracking");
        auto p=choose({Player{name,"#ZZZ","東京☆龍"}},*q);
        check(p&&p->name==name,"Unicode matching");
    }
    check(fold("é")==fold("é"),"normalization");
    check(letters("น้")==string("น้"),"combining marks");
    Query q;q.clan="Night";q.name="騎士";q.names={q.name,q.name,q.name};
    auto p=choose({{"騎士✨","#XYZ","Night"}},q);
    check(p&&p->approximate&&p->name=="騎士✨","recover omitted decoration");
    raises<Ambiguous>([&]{choose({{"騎士✨","#XYZ","Night"},{"騎士⚜","#ZZZ","Night"}},q);},"ambiguous symbols");
    q.name="✨";q.names={q.name,q.name,q.name};
    check(!choose({{"🏆","#ONE","Night"}},q),"unreadable symbols never collapse");
    check(choose({{"✨","#TWO","Night"},{"🏆","#ONE","Night"}},q)->tag=="#TWO","symbol-only exact");
    Api decorated({},[](const string& s)->string{
        if(s.find("members")!=string::npos)return R"({"items":[{"name":"Cloud","tag":"#SXY"}]})";
        return R"({"items":[{"name":"Night✨","tag":"#NNN"}]})";
    });
    q.name="Cloud";q.names={"Cloud","Cloud","Cloud"};
    check(decorated.resolve(q).clan=="Night✨","ornament in clan from API");
}
static void samples(){
    char path[]="/tmp/decklens-samples-XXXXXX";
    if(!mkdtemp(path))throw Error("mkdtemp");
    setenv("XDG_CONFIG_HOME",path,1);
    auto img=still("tests/frame.png");
    Options o;o.cmd="learn";o.lang="eng";
    Vision tutor(o);
    tutor.learn(img,"👨‍💻☆","夜の都",std::nullopt);
    o.cmd="scan";
    Vision reader(o);
    auto r=reader.read(img);
    check(r&&r->name=="👨‍💻☆"&&r->clan=="夜の都"&&r->nickModel=="образец","paired label recall");
    o.noExamples=true;
    Vision plain(o);
    auto original=plain.read(img);
    check(original&&original->name=="Nova","examples bypass");
    for(int y=65;y<106;++y)for(int x=46;x<240;++x)
        std::fill_n(img.pixel(x,y),3,0);
    r=reader.read(img);
    check(!r||r->nickModel!="образец","reject erased name");
    fs::remove_all(path);
}
static void distanceTests(){
    std::mt19937 rand(2107);
    Glyphs alphabet=U"015AbаБ東京🎯́محمدก";
    auto randomWord=[&](size_t n){
        Glyphs s;
        while(s.size()<n)s+=alphabet[rand()%alphabet.size()];
        return s;
    };
    for(int n:{0,1,2,7,31,32,63,64,65,90})for(int i=0;i<60;++i){
        auto a=randomWord(n),b=randomWord(rand()%95);
        check(Myers(a).distance(b)==rowDistance(a,b),"Unicode edit distance");
        check(Myers(a).distance(a)==0,"identity at bit boundary");
    }
}
static History formTests(){
    auto c=Json::parse(R"({"id":37,"name":"X","maxEvolutionLevel":3,"iconUrls":{"medium":"base","evolutionMedium":"e","heroMedium":"h"}})");
    check(formOf(c).kind==0&&formOf(c).image=="base","max level alone never implies form");
    c.put("evolutionLevel",Json::num(1));
    check(formOf(c).kind==1&&formOf(c).image=="e","evo");
    c.put("evolutionLevel",Json::num(2));
    check(formOf(c).kind==2&&formOf(c).image=="h","hero");
    c.put("evolutionLevel",Json::num(3));
    check(formOf(c).kind==3&&formOf(c).image=="base","unknown form");
    auto log=Json::array();
    for(int i=0;i<4;i++){
        auto item=Json::parse(R"({"type":"PvP","team":[{"tag":"#ABC","cards":[]}],"opponent":[{}]})");
        item.put("battleTime",Json::str(to_string(100+i)));
        auto cards=item["team"].at(0)["cards"];
        for(int j=0;j<8;j++){
            auto card=Json::parse(c.dump());
            int id=1+(j+i)%8;
            card.put("id",Json::num(id));
            card.put("name",Json::str("Card "+to_string(id)));
            card.put("evolutionLevel",Json::num(id==2?1:id==1?min(i,2):0));
            cards.push(card);
        }
        log.push(item);
    }
    auto h=summarize(log,"#ABC","auto");
    check(h.total==4&&h.count==2&&h.last=="103","forms separate variants and order does not");
    check(h.forms.at(5).id==1&&h.forms.at(5).kind==2&&h.forms.at(6).kind==1,"id and form aligned");
    auto msg=h.message("Nova");
    check(msg.find("Card 1 [ГЕРОЙ]")!=string::npos&&msg.find("Card 2 [ЭВО]")!=string::npos,"badges in text");
    return h;
}
static void fastTests(const History& history){
    char path[]="/tmp/decklens-index-XXXXXX";
    if(!mkdtemp(path))throw Error("mkdtemp");
    int64_t t=50000;
    auto clock=[&]{return t;};
    FastIndex idx(path,clock);
    check(idx.preload()==0,"no local data");
    vector<Player> group;
    for(int k=0;k<14998;k++)group.push_back({"Other"+to_string(k),"#X"+to_string(10000+k),"JAPAN"});
    group.push_back({"Lynx Moon","#ABC","JAPAN"});
    group.push_back({"AIRON","#YYY","JAPAN"});
    auto s=idx.publish("JAPAN",300,std::move(group));
    check(s->exact("airon")->tag=="#YYY"&&!s->exact("Airo"),"unique among 15k");
    auto split=s->exact("A i r o n"),joined=s->exact("LynxMoon");
    check(split&&split->tag=="#YYY"&&split->approximate&&joined&&joined->tag=="#ABC"&&joined->approximate,
          "fast lookup matches OCR spacing in both directions and reports a correction");
    Query q;q.clan="JAPAN";q.names={"LyNnx moon","LyNnnx mvoon","lynNx mooon"};
    auto best=choose(s->players,q,s.get());
    check(best&&best->tag=="#ABC"&&best->approximate,"prepared fuzzy search");
    check(choose(s->players,q)->tag==best->tag,"fuzzy result agrees");
    idx.storeDeck("#ABC","auto",history);
    t+=12;
    FastIndex fresh(path,clock);
    check(fresh.preload()==15000,"read full snapshot from disk");
    int calls=0;
    Api cached({},[&](const string&)->string{++calls;throw Error("unexpected network");},&fresh);
    q.name="airon";
    check(cached.resolve(q).tag=="#YYY"&&calls==0&&cached.warm("japan")->clanCount==300,"index instead of API");
    q.name="A i r o n";
    check(cached.resolve(q).approximate&&choose(s->players,q,s.get())->approximate&&calls==0,
          "spacing correction survives callers and a persisted index");
    auto restored=fresh.deck("ABC","auto");
    check(restored&&restored->age==12&&restored->h.forms.at(5).image=="h"&&restored->h.forms.at(6).kind==1,"persist hero and evo");
    check(!fresh.deck("#ABC","pvp")&&!fresh.deck("#YYY","auto"),"deck isolation");
    raises<Error>([&]{idx.publish("JAPAN",1,{{"wrong","#AAA","wrong"}});},"invalid cache entry");
    check(idx.get("Japan")==s,"failed save keeps original");
    idx.publish("ABC123",2,{{"Twin","#AAA","ABC123"},{"twin","#BBB","ABC123"}});
    raises<Ambiguous>([&]{idx.get("АВС123")->exact("Twin");},"twin in lookalike clan");
    idx.publish("ABC123",2,{{"A I R O N","#AAA","ABC123"},{"Airon","#BBB","ABC123"}});
    raises<Ambiguous>([&]{idx.get("ABC123")->exact("Air on");},"two tags differing only by spacing");
    idx.publish("ABC123",2,{{"AIRON","#AAA","ABC123"},{"AIRON🎯","#BBB","ABC123"}});
    raises<Ambiguous>([&]{idx.get("ABC123")->exact("AIRON");},"symbols in competing name");
    t=50000+FastIndex::deckTTL;
    check(!fresh.deck("#ABC","auto")&&fresh.get("JAPAN"),"deck expires first");
    t=50000+FastIndex::rosterTTL;
    check(!fresh.get("JAPAN"),"no stale roster");
    Options o;o.fast=true;o.refresh=true;
    Api broken(o,[](const string& url)->string{
        if(url.starts_with("/clans?"))return R"({"items":[{"name":"Skyline","tag":"#AAA"},{"name":"Skyline","tag":"#BBB"}]})";
        if(url.ends_with("%23AAA/members"))return R"({"items":[{"name":"Nova","tag":"#AAA"}]})";
        throw Error("offline");
    },&idx);
    raises<Error>([&]{broken.warm("Skyline");},"fail if roster incomplete");
    check(!idx.get("Skyline"),"no partial index on failure");
    fs::remove_all(path);
    PairGate gate;
    Reading r{"AIRON","Japan",179,false,93,91};
    check(!gate.add(r,1.)&&gate.add(r,1.1),"two strong frames");
    r.nc=35;
    check(!gate.add(r,1.2),"bad score");
    r.nc=99;
    check(!gate.add(r,1.3)&&!gate.add(r,3.),"time limit");
    r.seconds=180;
    check(!gate.add(r,3.1),"timer jumped");
    r.replay=true;
    check(!gate.add(r,3.2),"mode change");
    r.name="Aaron";
    check(!gate.add(r,3.3),"different name");
    auto early=gate.select(r,3.4,{});
    check(early&&early->name=="Aaron"&&early->clan=="Japan"&&early->replay&&early->names.empty(),
          "early replay lookup carries exact labels only");
    check(!gate.select(r,3.5,{},false),"roster retry waits for the tracker");
    Query held;held.name="A aron";held.names={"Aaron","A aron","A Aron"};
    auto tracked=gate.select(r,3.6,held);
    check(tracked&&tracked->names==held.names&&tracked->name==held.name,
          "preserve stronger tracker evidence on an early match");
}
static void liveCases(){
    Options o;o.live=true;
    Query q;q.clan="JAPAN";q.name="Airon";
    auto log=Json::parse(R"([{"type":"PvP","battleTime":"001","team":[{"tag":"#XYZ","cards":[]}],"opponent":[{}]}])");
    for(int k=0;k<8;++k){
        auto card=Json::object();card.put("name",Json::str("Card "+to_string(k)));
        card.put("id",Json::num(k+1));card.put("evolutionLevel",Json::num(k%3));
        log.at(0)["team"].at(0)["cards"].push(card);
    }
    int requests=0,n=1;
    auto mock=[&](const string& path,double until)->string{
        ++requests;
        if(!until)throw Error("no deadline");
        if(path.starts_with("/clans?name=JAPAN&limit=")){
            auto doc=Json::object(),items=Json::array();
            for(int i=1;i<=n;++i){
                auto row=Json::object();
                row.put("name",Json::str("JAPAN"));row.put("tag",Json::str("#C"+to_string(500+i)));
                row.put("clanScore",Json::num(20000-i));row.put("badgeId",Json::num(i==n?17:5));
                items.push(row);
            }
            doc.put("items",items);return doc.dump();
        }
        if(path=="/clans/%23C"+to_string(500+n)+"/members")
            return R"({"items":[{"name":"AIRON","tag":"#XYZ"}]})";
        if(path.ends_with("/members"))return R"({"items":[{"name":"Hero","tag":"#TAG"}]})";
        if(path=="/players/%23XYZ/battlelog")return log.dump();
        throw Error("unplanned lookup");
    };
    auto r=lookupLive(o,q,{},now()+1,mock);
    check(requests==3&&!r.partial&&r.player.tag=="#XYZ"&&r.h.cards.size()==8,"new player in three requests");
    r=lookupLive(o,q,{},now()+1,mock);
    check(requests==6&&r.h.forms[2].kind==2,"no cross-game cache");
    requests=0;n=300;
    raises<Miss>([&]{lookupLive(o,q,{17},now()+1,mock);},"strict mode cannot confirm 300");
    check(requests==1,"avoid unfinishable work");
    requests=0;o.tentative=true;
    r=lookupLive(o,q,{17},now()+1,mock);
    check(r.partial&&r.total==300&&r.checked==1&&requests==3&&r.player.tag=="#XYZ","badge reorders, never confirms partial");
    requests=0;
    raises<Miss>([&]{lookupLive(o,q,{5},now()+.15,mock);},"wrong badge, skip instead of unrelated deck");
    check(requests<=5,"one page, up to three initial rosters and one paced refill");
    requests=0;
    raises<Miss>([&]{lookupLive(o,q,{},now()-.001,mock);},"late OCR");
    check(requests==0,"no API if OCR timed out");
    n=2;requests=0;
    auto twin=[&](const string& p,double d){
        if(p=="/clans/%23C501/members")return string(R"({"items":[{"name":"Airon","tag":"#NEW"}]})");
        return mock(p,d);
    };
    raises<Ambiguous>([&]{lookupLive(o,q,{},now()+1,twin);},"two returned identities");
    n=1;requests=0;
    auto slow=[&](const string& p,double d){
        if(p.ends_with("battlelog"))std::this_thread::sleep_for(std::chrono::milliseconds(25));
        return mock(p,d);
    };
    raises<Miss>([&]{lookupLive(o,q,{},now()+.015,slow);},"never use a late result");
    auto paged=[&](const string& p,double d){
        if(p.ends_with("limit=400"))throw BadQuery("400");
        if(p.ends_with("limit=50"))return string(R"({"items":[],"paging":{"cursors":{"after":"p+/="}}})");
        if(p.find("after=")!=string::npos&& !p.ends_with("p%2B%2F%3D"))throw Error("bad cursor");
        return mock(p,d);
    };
    check(!lookupLive(o,q,{},now()+1,paged).partial,"smaller page retry and cursor");
    auto cut=[&](const string& p,double d){
        if(p.ends_with("members"))
            return string(R"({"items":[{"name":"AIRON","tag":"#XYZ"}],"paging":{"cursors":{"after":"a"}}})");
        return mock(p,d);
    };
    raises<Miss>([&]{lookupLive(o,q,{},now()+1,cut);},"truncated member list cannot prove a match");
    Badges badges;
    Image im{56,56,vector<uint8_t>(56*56*3)},other=im;
    for(int y=0;y<56;y++)for(int x=0;x<56;x++){
        auto v=im.pixel(x,y);v[0]=x<28?240:30;v[1]=y<28?160:60;
        auto w=other.pixel(x,y);w[2]=v[0];w[1]=v[1];
    }
    badges.add(5,other);badges.add(17,im);
    auto ranks=badges.rank(im,28,28,56);
    check(!ranks.empty()&&ranks.front()==17,"template matching");
    check(o.budget==10000,"ten-second live default");
    BadgeVotes votes;
    votes.add("JAPAN",{17,5},1);
    votes.add("Japan",{17},1.2);
    votes.add("Japan",{5},1.4);
    check(votes.best("JAPAN")==vector<int>({17,5}),"multi-frame vote tolerates a bad frame");
    check(votes.best("OTHER").empty(),"no carry across different clans");
    votes.add("Japan",{},1.5);
    check(votes.best("Japan").front()==17,"one low-contrast frame does not erase the vote");
    votes.add("Japan",{6},3.6);
    check(votes.best("Japan")==vector<int>({6}),"reset after gap");
    votes.reset();check(votes.best("Japan").empty(),"reset between battles");
    Image changed{84,84,vector<uint8_t>(84*84*3,45)};
    for(int y=0;y<53;++y)for(int x=0;x<48;++x){
        auto v=changed.pixel(21+x,13+y);
        auto w=im.pixel(x*56/48,y*56/53);
        for(int k=0;k<3;++k)v[k]=(x<5||y<5)?200:w[k]*3/4+20;
    }
    auto dim=badges.rank(changed,42,42,54);
    check(!dim.empty()&&dim.front()==17,"reduced badge with shift, trim and brightness change");
    Options byTag=o;byTag.clanTag="#C501";
    requests=0;
    auto direct=[&](const string& path,double until){
        if(path=="/clans/%23C501"){
            ++requests;
            return string(R"({"tag":"#C501","name":"JAPAN","members":1,"memberList":[{"name":"Airon","tag":"#XYZ"}]})");
        }
        return mock(path,until);
    };
    check(lookupLive(byTag,q,{},now()+1,direct).player.tag=="#XYZ"&&requests==2,"full roster via tag avoids an extra request");
    auto truncated=[&](const string& path,double until){
        if(path=="/clans/%23C501"){
            ++requests;return string(R"({"tag":"#C501","name":"JAPAN","members":2,"memberList":[]})");
        }
        return mock(path,until);
    };
    requests=0;
    check(lookupLive(byTag,q,{},now()+1,truncated).player.tag=="#XYZ"&&requests==3,"count mismatch forces members query");
    n=4;
    auto four=[&](const vector<string>& paths,double until,const OnReply& accept,PriorityRequest& job){
        check(!accept(0,mock(paths[0],until))&&!job.path.empty(),"a fourth roster does not delay the log");
        job.ready(mock(job.path,job.deadline));
        for(size_t i=1;i<paths.size();++i)accept(i,mock(paths[i],until));
    };
    bool early=false;
    auto verified=lookupLive(o,q,{17},now()+1,mock,four,[&](const LiveResult& v){
        early=v.partial&&v.checked==1&&v.h.cards.size()==8;
    });
    check(early&&verified.checked==4&&!verified.partial,"verify all four after preview");
    n=6;
    auto dual=[&](const vector<string>& paths,double until,const OnReply& accept,PriorityRequest&){
        check(paths.size()==6&&until>now(),"batch has time and six paths");
        check(accept(5,mock(paths.at(5),until)),"first exact hit stops new work");
        accept(0,twin(paths.at(0),until));
    };
    raises<Ambiguous>([&]{lookupLive(o,q,{},now()+1,mock,dual);},"in-flight namesake cancels tentative result");
    auto flipped=[&](const vector<string>& paths,double until,const OnReply& accept,PriorityRequest&){
        check(paths.front().find("506")!=string::npos,"prioritize likely emblem");
        accept(1,mock(paths[1],until));accept(0,mock(paths[0],until));
    };
    auto mixed=lookupLive(o,q,{17},now()+1,mock,flipped);
    check(mixed.partial&&mixed.checked==2&&mixed.total==6,"out-of-order responses with exact hit");
    int previews=0,logs=0;
    auto firstDeck=[&](const LiveResult& result){
        check(result.partial&&result.checked==1&&result.h.cards.size()==8,"preview includes an actual deck");
        ++previews;
    };
    n=2;requests=0;
    auto staggered=[&](const vector<string>& paths,double until,const OnReply& accept,PriorityRequest& logJob){
        accept(1,mock(paths.at(1),until));
        check(logJob.path=="/players/%23XYZ/battlelog"&&logJob.deadline>until,"schedule history as soon as the first roster hits");
        ++logs;
        logJob.ready(mock(logJob.path,logJob.deadline));
        check(previews==1,"tentative result delivered before slow second roster");
        accept(0,mock(paths.at(0),until));
    };
    auto full=lookupLive(o,q,{},now()+1,mock,staggered,firstDeck);
    check(!full.partial&&full.checked==2&&requests==4&&logs==1,"finalize hit without another log request");
    auto lateTwin=[&](const vector<string>& paths,double until,const OnReply& accept,PriorityRequest& logJob){
        accept(1,mock(paths.at(1),until));
        logJob.ready(mock(logJob.path,logJob.deadline));
        accept(0,twin(paths.at(0),until));
    };
    raises<Ambiguous>([&]{lookupLive(o,q,{},now()+1,mock,lateTwin,firstDeck);},"retract preliminary hit after a late twin");
    check(previews==2,"preliminary hit sent exactly once per search");
    auto strict=o;strict.tentative=false;
    raises<Ambiguous>([&]{lookupLive(strict,q,{},now()+1,mock,lateTwin,firstDeck);},"strict mode still checks the twin");
    check(previews==2,"strict mode never flashes a candidate");
    auto badLog=[&](const vector<string>& paths,double until,const OnReply& accept,PriorityRequest& logJob){
        accept(1,mock(paths.at(1),until));
        logJob.ready("[]");
    };
    raises<Error>([&]{lookupLive(o,q,{},now()+1,mock,badLog,firstDeck);},"missing history never gets a preview");
    check(previews==2,"no empty previews");
    check(nickKey("A I R　O N")==nickKey("aIroN"),"Unicode and asymmetric nickname spacing");
    check(nickKey("A ✨ B")!=nickKey("AB"),"nickname punctuation preserved");
    PairGate spaced;
    check(!spaced.add({"A i r o n","JAPAN",178,false,97,96},.05)&&
            spaced.add({"Airon","JAPAN",178,false,93,97},.12),"fast match across spacing");
    n=1;requests=0;
    Query gaps=q;gaps.name="A   I R O N";
    auto compact=lookupLive(o,gaps,{},now()+1,mock);
    check(compact.player.tag=="#XYZ"&&compact.player.name=="AIRON","spaced input keeps API spelling");
    auto across=[&](const string& path,double until){
        if(path.ends_with("/members"))return string(R"({"items":[{"name":"A I R O N","tag":"#XYZ"}]})");
        return mock(path,until);
    };
    check(lookupLive(o,q,{},now()+1,across).player.tag=="#XYZ","spaced output");
    auto nearTwin=[&](const string& path,double until){
        if(path.ends_with("/members"))return string(R"({"items":[{"name":"Airon","tag":"#XYZ"},{"name":"A I R O N","tag":"#ZZZ"}]})");
        return mock(path,until);
    };
    raises<Ambiguous>([&]{lookupLive(o,gaps,{},now()+1,nearTwin);},"two tags differ by spacing");
    Tracker noisy;
    optional<Query> panda;
    int tick=0;
    for(string name:{"panNda eyes","panNnda evyes","panNda eyses"}){
        panda=noisy.add({name,"JAPAN",177,true},.1*tick++);
    }
    check(panda&&panda->name.empty()&&coherent(*panda),"coherent readings with no literal majority");
    auto pandaMock=[&](const string& path,double until){
        if(path.ends_with("/members"))return string(R"({"items":[{"name":"panda eyes","tag":"#XYZ"}]})");
        return mock(path,until);
    };
    check(lookupLive(o,*panda,{},now()+1,pandaMock).player.name=="panda eyes","match unstable readings against roster");
    LiveRetry retry;
    Query wrong=q;wrong.name="Alien";
    requests=0;
    raises<NeedName>([&]{lookupLive(o,wrong,{},now()+1,mock,{},{},&retry);},"ask for another frame");
    check(requests==2&&retry.players.size()==1,"retain one roster in memory");
    raises<NeedName>([&]{lookupLive(o,wrong,{},now()+1,mock,{},{},&retry);},"second reading still wrong");
    check(requests==2,"no refetch on repeated mismatch");
    check(lookupLive(o,q,{},now()+1,mock,{},{},&retry).player.tag=="#XYZ"&&requests==3,"fresh name reuses current roster");
    Tracker noClan;
    Reading solo{"A i r o n","",173,true,95,0,"eng","",true};
    check(!noClan.add(solo,0)&&!noClan.add(solo,.1),"two missing clan frames are not enough");
    solo.name="Airon";
    auto single=noClan.add(solo,.2);
    check(single&&single->clan.empty()&&single->name=="Airon","stable OCR without clan");
    Options mine=o;mine.me="#OWN";
    int ownCalls=0;
    auto ownLog=[&](const string& path,double){
        check(path=="/players/%23OWN/battlelog","own journal first");
        ++ownCalls;
        auto event=log.at(0);
        auto cards=event["team"];
        cards.at(0).put("name",Json::str("A I R O N"));
        event.put("opponent",cards);
        event.put("team",Json::parse(R"([{"tag":"#OWN"}])"));
        auto journal=Json::array();journal.push(event);
        string body=journal.dump();
        event.put("team",cards);event.put("opponent",Json::parse("[{}]"));
        return body;
    };
    auto replaySolo=lookupLive(mine,*single,{},now()+1,ownLog);
    check(ownCalls==1&&replaySolo.h.cards.size()==8&&replaySolo.player.tag=="#XYZ","clanless replay in one request");
    single->replay=false;
    int visits=0;
    auto rankMock=[&](const string& path,double until)->string{
        ++visits;
        if(path.ends_with("/pathoflegend/players?limit=1000"))
            return R"({"items":[{"name":"A I R O N","tag":"#XYZ"},{"name":"Airon","tag":"#DDD","clan":{"name":"Clan"}}]})";
        if(path.ends_with("/rankings/players?limit=1000"))return R"({"items":[]})";
        if(path=="/players/%23XYZ")return R"({"name":"Airon","tag":"#XYZ"})";
        return mock(path,until);
    };
    auto rankHit=lookupLive(o,*single,{},now()+1,rankMock);
    check(rankHit.partial&&rankHit.player.tag=="#XYZ"&&visits==4,"rank candidate must be checked and provisional");
    auto oneBoard=[&](const string& path,double until){
        if(path.ends_with("/rankings/players?limit=1000"))return string{};
        return rankMock(path,until);
    };
    check(lookupLive(o,*single,{},now()+1,oneBoard).partial,"season with only one board");
    raises<Miss>([&]{lookupLive(o,*single,{},now()+1,[](const string&,double){return string{};});},"both boards unavailable");
    auto changedClan=[&](const string& path,double until){
        if(path=="/players/%23XYZ")return string(R"({"name":"Airon","tag":"#XYZ","clan":{"tag":"#BYE"}})");
        return rankMock(path,until);
    };
    raises<Miss>([&]{lookupLive(o,*single,{},now()+1,changedClan);},"reject member of new clan");
    auto noHits=[](const string&,double){return string(R"({"items":[]})");};
    raises<Miss>([&]{lookupLive(o,*single,{},now()+1,noHits);},"never guess unknown clanless player");
    auto tie=[&](const string& path,double until){
        if(path.ends_with("/rankings/players?limit=1000"))return string(R"({"items":[{"tag":"#ALT","name":"Airon"}]})");
        return rankMock(path,until);
    };
    raises<Ambiguous>([&]{lookupLive(o,*single,{},now()+1,tie);},"clanless ranking namesakes");
    std::fill(im.rgb.begin(),im.rgb.end(),60);
    check(badges.rank(im,28,28,56).empty(),"uniform patches have no badge");
}
int main(){
    try{
        normalization();lookup();matching();statistics();files();loggedReplay();multilingual();samples();commonClan();
        distanceTests();fastTests(formTests());liveCases();
        cout<<"Проверок пройдено — "<<checks<<"\n";
    }catch(const std::exception& e){cerr<<"Ошибка после "<<checks<<" проверок — "<<e.what()<<'\n';return 1;}
}
