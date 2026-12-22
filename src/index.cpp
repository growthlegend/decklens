#include "index.hpp"
#include <ctime>
namespace dl {
static fs::path cacheDir(){
    auto x=std::getenv("XDG_CACHE_HOME"),h=std::getenv("HOME");
    if(x&&*x)return fs::path(x)/"decklens"/"v1";
    if(!h)throw Error("Не задан HOME или XDG_CACHE_HOME.");
    return fs::path(h)/".cache"/"decklens"/"v1";
}
FastIndex::FastIndex(fs::path dir,std::function<int64_t()> timeSource):
    directory(dir.empty()?cacheDir():std::move(dir)),seconds(std::move(timeSource)){
    if(!seconds)seconds=[](){return int64_t(std::time(nullptr));};
}
fs::path FastIndex::groupFile(const string& key)const{
    // Bounded, deterministic file name. The full key is also checked after loading.
    uint64_t id=14695981039346656037ULL;
    for(unsigned char b:key){id^=b;id*=1099511628211ULL;}
    return directory/("group-"+to_string(id)+".json");
}
fs::path FastIndex::deckFile(const string& id,const string& mode)const{
    if(mode!="auto"&&mode!="pvp"&&mode!="pathoflegend")throw Error("Проверь --mode.");
    return directory/("deck-"+tag(id).substr(1)+"-"+mode+".json");
}
void Snapshot::build(){
    features.clear();features.reserve(players.size());
    byName.clear();visualCount.clear();
    byName.reserve(players.size());visualCount.reserve(players.size());
    for(size_t i=0;i<players.size();++i){
        auto& p=players[i];
        if(p.name.empty()||p.clan.empty()||clanKey(p.clan)!=key)
            throw Error("Несовместимая запись в индексе.");
        byName[fold(p.name)].push_back(i);
        features.emplace_back(p.name);
        auto v=visual(p.name);
        if(!v.empty())++visualCount[v];
    }
}
optional<Player> Snapshot::exact(const string& name)const{
    auto it=byName.find(fold(name));
    if(it==byName.end())return {};
    if(it->second.size()!=1)throw Ambiguous("Ник встречается у нескольких игроков. Нужен тег.");
    auto& p=players[it->second.front()];
    auto v=visual(p.name);
    if(!v.empty()&&visualCount.at(v)>1)throw Ambiguous("В индексе несколько визуально одинаковых ников. Нужен тег.");
    return p;
}
static bool fresh(int64_t fetched,int64_t current,int ttl){
    return fetched>0&&current>=fetched&&current-fetched<ttl;
}
std::shared_ptr<const Snapshot> FastIndex::readGroup(const fs::path& file)const{
    if(!fs::exists(file))return {};
    auto doc=load(file,true,32*1024*1024);
    auto s=std::make_shared<Snapshot>();
    s->key=doc["key"].text();
    s->fetched=doc["time"].number();
    if(doc["version"].number()!=1||!fresh(s->fetched,seconds(),rosterTTL)||
       s->key.empty()||file!=groupFile(s->key))return {};
    auto count=doc["clans"].number();
    auto list=doc["players"];
    if(count<1||count>400||!list.is(json_type_array)||list.size()>40000||
       int64_t(list.size())!=doc["size"].number())return {};
    s->clanCount=int(count);
    s->players.reserve(list.size());
    for(size_t i=0;i<list.size();++i){
        auto p=list.at(i);
        if(p.size()!=3)return {};
        s->players.push_back({clean(p.at(0).text()),tag(p.at(1).text()),clean(p.at(2).text())});
    }
    s->build();
    return s;
}
size_t FastIndex::preload(){
    if(!fs::is_directory(directory))return 0;
    vector<pair<fs::file_time_type,fs::path>> files;
    for(auto& f:fs::directory_iterator(directory)){
        if(f.path().filename().string().starts_with("group-")&&f.path().extension()==".json"){
            std::error_code e;auto stamp=f.last_write_time(e);
            if(!e)files.emplace_back(stamp,f.path());
        }
    }
    std::sort(files.rbegin(),files.rend());
    size_t n=0;
    for(auto& [ts,p]:files){
        if(stop||groups.size()>=12)break;
        try{
            auto s=readGroup(p);
            if(!s)continue;
            groups[s->key]=s;n+=s->players.size();
        }catch(const Error& e){cerr<<"Индекс пропущен — "<<e.what()<<'\n';}
    }
    return n;
}
std::shared_ptr<const Snapshot> FastIndex::get(const string& label){
    const auto key=clanKey(label);
    std::lock_guard guard(lock);
    if(auto it=groups.find(key);it!=groups.end()){
        if(fresh(it->second->fetched,seconds(),rosterTTL))return it->second;
        groups.erase(it);
    }
    try{
        auto s=readGroup(groupFile(key));
        if(!s||s->key!=key)return {};
        if(groups.size()>=12)groups.erase(groups.begin());
        return groups[key]=s;
    }catch(const Error& e){cerr<<"Индекс пропущен — "<<e.what()<<'\n';return {};}
}
std::shared_ptr<const Snapshot> FastIndex::publish(const string& label,int count,vector<Player> players){
    if(count<1||count>400||players.size()>40000)throw Error("Слишком большой индекс.");
    auto s=std::make_shared<Snapshot>();
    s->key=clanKey(label);s->clanCount=count;s->fetched=seconds();s->players=std::move(players);
    s->build();
    Json doc=Json::object(),list=Json::array();
    doc.put("version",Json::num(1));doc.put("key",Json::str(s->key));
    doc.put("clans",Json::num(count));doc.put("time",Json::num(s->fetched));
    for(auto& p:s->players){
        auto row=Json::array();
        row.push(Json::str(p.name));row.push(Json::str(tag(p.tag)));row.push(Json::str(p.clan));
        list.push(row);
    }
    doc.put("players",list);doc.put("size",Json::num(s->players.size()));
    if(stop)throw Error("Остановлено.");
    save(groupFile(s->key),doc);
    std::lock_guard guard(lock);
    if(groups.size()>=12&&!groups.count(s->key))groups.erase(groups.begin());
    groups[s->key]=s;
    return s;
}
optional<CachedDeck> FastIndex::deck(const string& id,const string& mode)const{
    auto file=deckFile(id,mode);
    if(!fs::exists(file))return {};
    try{
        auto j=load(file,true);
        auto t=j["time"].number(),current=seconds();
        if(j["id"].text()!=tag(id)||j["filter"].text()!=mode||!fresh(t,current,deckTTL))return {};
        auto cards=j["cards"];
        auto n=j["count"].number(),total=j["total"].number();
        if(cards.size()!=8||n<=0||n>total||total>10||j["mode"].text().empty())return {};
        History h{clean(j["mode"].text()),clean(j["last"].text()),int(n),int(total),{}};
        for(int i=0;i<8;++i){
            auto row=cards.at(i);
            auto card=clean(row["name"].text());
            h.forms.push_back(formOf(row));
            if(card.empty())return {};
            h.cards.push_back(card);
        }
        return CachedDeck{std::move(h),int(current-t)};
    }catch(const Error&){return {};}
}
void FastIndex::storeDeck(const string& id,const string& mode,const History& h){
    if(h.cards.size()!=8||h.count<1||h.count>h.total||h.total>10)throw Error("Некорректная статистика.");
    auto j=Json::object(),cards=Json::array();
    for(size_t i=0;i<h.cards.size();++i){
        auto f=i<h.forms.size()?h.forms[i]:Form{};
        auto card=Json::object(),urls=Json::object();
        card.put("name",Json::str(h.cards[i]));
        card.put("id",Json::num(f.id));card.put("evolutionLevel",Json::num(f.kind));
        urls.put("medium",Json::str(f.image));card.put("iconUrls",urls);cards.push(card);
    }
    j.put("cards",cards);j.put("mode",Json::str(h.mode));j.put("last",Json::str(h.last));
    j.put("filter",Json::str(mode));j.put("id",Json::str(tag(id)));
    j.put("count",Json::num(h.count));j.put("total",Json::num(h.total));j.put("time",Json::num(seconds()));
    save(deckFile(id,mode),j);
}
bool PairGate::add(const Reading& r,double stamp){
    bool strong=r.nc>=75&&r.cc>=80&&chars(letters(r.name)).size()>=3&&chars(letters(r.clan)).size()>=3;
    bool ok=strong&&previous&&stamp>when&&stamp-when<=.75&&r.replay==previous->replay&&
        r.seconds>=0&&previous->seconds>=r.seconds&&previous->seconds-r.seconds<=2&&
        nickKey(previous->name)==nickKey(r.name)&&clanKey(previous->clan)==clanKey(r.clan);
    if(strong)previous=r;else previous.reset();
    when=stamp;
    return ok;
}
}
