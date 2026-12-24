#include "live.hpp"
#include "matcher.hpp"
#include "catalog.hpp"
#include "recovery.hpp"
#include <tuple>
namespace dl {
namespace {
struct Candidate {
    string name,id;
    int emblem;
    bool same,active;
    int64_t score,members;
};
void checkTime(double end){
    if(stop)throw Error("Остановлено.");
    if(now()>=end)throw Miss("Время поиска истекло. Подтверждённой колоды нет.");
}
vector<string> clanLabels(const Query& q){
    vector<string> labels{clean(q.clan)};
    if(q.manual||q.name.empty()||q.clan.empty())return labels;
    set<string> seen{fold(q.clan)};
    auto add=[&](const string& text){
        if(labels.size()<3&&chars(text).size()>=3&&seen.insert(fold(text)).second)
            labels.push_back(clean(text));
    };
    for(auto& [name,clan]:q.pairs){
        if(nickKey(name)!=nickKey(q.name))return {};
        add(clan);
    }
    auto primary=chars(clanKey(q.clan));
    for(auto& label:q.alternatives){
        auto other=chars(clanKey(label));
        if(other==primary||(primary.size()>=5&&rowDistance(primary,other)==1))add(label);
    }
    return labels;
}
}
bool LiveAttempts::admit(const Query& q){
    if(q.name.empty()&&(q.names.size()<3||!coherent(q)))return false;
    auto labels=clanLabels(q);
    if(labels.empty())return false;
    for(auto& label:labels)label=fold(label);
    std::sort(labels.begin(),labels.end());
    if(q.clan.empty())labels.push_back(nickKey(q.name));
    auto names=q.names;
    names.push_back(q.name);
    if(tried.size()<3&&tried.insert(labels).second){
        auto journal=std::move(retry.journal);
        auto hints=std::move(retry.verifiedHints);
        retry={};
        retry.verifiedHints=std::move(hints);
        if(q.replay)retry.journal=std::move(journal);
        lastNames=std::move(names);
        return true;
    }
    bool roster=!retry.players.empty()&&retry.key==clanKey(q.clan);
    if(!roster&&!(q.replay&&retry.journal&&tried.contains(labels)))return false;
    if(lastNames==names)return false;
    lastNames=std::move(names);
    retry.journalOnly=!roster;
    return true;
}
namespace {
// One object per network pass. The deadline, current reading and transport
// are shared across stages. No game-specific state survives a completed pass.
class LiveSearch {
    const Options& o;
    const vector<int>& ranks;
    const double deadline;
    const TimedFetch& fetch;
    const BatchFetch& batch;
    const PublishLive& preview;
    LiveRetry* retry;
    PlayerCatalog* catalog;
    Query q;
    string nick;
    const string key;
    const bool solo;
    const vector<string> labels;
    set<string> keys;
    optional<SeenPlayer> local;
    vector<Candidate> list;
    bool more=false;
    Json included;
    double slowest=0;

    Json read(const string& path);
    History history(const Json& data,const string& id);
    LiveResult report(Player,bool partial,string from,int count=0);
    void retainRosters(vector<Player>&,int checked,int total,bool partial,string source={});
    optional<LiveResult> recentEncounter();
    optional<LiveResult> localCandidate();
    LiveResult shortClan();
    LiveResult rankings();
    void discoverClans();
    LiveResult probeRosters();
public:
    LiveSearch(const Options& opts,const Query& initial,const vector<int>& badges,double until,
               const TimedFetch& request,const BatchFetch& parallel,const PublishLive& publish,
               LiveRetry* retained,PlayerCatalog* db):
        o(opts),ranks(badges),deadline(until),fetch(request),batch(parallel),preview(publish),
        retry(retained),catalog(db),q(initial),nick(nickKey(q.name)),key(clanKey(q.clan)),
        solo(key.empty()&&opts.clanTag.empty()),labels(clanLabels(q)){}
    LiveResult run();
};

LiveResult LiveSearch::run(){
    checkTime(deadline);
    if(q.requiredBadge){
        if(!o.tentative||!o.clanTag.empty()||q.manual||solo||ranks.empty()||ranks.front()!=q.requiredBadge)
            throw NeedName("Нет подтверждения эмблемы.");
        if(q.replay&&!o.me.empty()){
            if(auto found=recentEncounter())return std::move(*found);
        }
        if(catalog){
            if(auto found=localCandidate())return std::move(*found);
        }
        // Minority votes can never start a speculative clan or roster scan.
        throw NeedName("Пока нет подтверждения по нику, клану и эмблеме.");
    }
    if(nick.empty()&&(q.names.size()<3||!coherent(q)))throw Miss("Нет согласованных чтений ника.");
    if(labels.empty())throw NeedLabels("Не совпадают ники на разных кадрах.");
    for(auto& label:labels)keys.insert(clanKey(label));
    if(q.replay&&!o.me.empty()&&o.clanTag.empty()){
        if(auto answer=recentEncounter())return std::move(*answer);
        if(retry&&retry->journalOnly)throw NeedName("Уточняю ник по журналу твоих боёв.");
    }
    if(retry&&retry->key==key&&!key.empty()&&!retry->players.empty()){
        if(retry->partial&&!o.tentative)throw Miss("Для полной проверки нужны все составы.");
        if(retry->partial)q.names.clear(); // Only a new exact reading can rescue a partial scan.
        if(auto p=choose(retry->players,q)){
            auto answer=report(*p,retry->partial,retry->source,retry->checked);
            answer.total=retry->total;
            return answer;
        }
        throw NeedName("Уточняю ник по уже полученным составам.");
    }
    if(auto answer=localCandidate())return std::move(*answer);
    if(solo&&o.tentative&&!q.replay&&!o.me.empty())
        if(auto answer=recentEncounter())return std::move(*answer);
    if(solo)return rankings();
    if(o.clanTag.empty()&&chars(clean(q.clan)).size()<3)return shortClan();
    discoverClans();
    return probeRosters();
}

Json LiveSearch::read(const string& path){
    checkTime(deadline);
    auto start=now();
    auto doc=Json::parse(fetch(path,deadline));
    slowest=max(slowest,now()-start);
    checkTime(deadline);
    if(catalog&&path.ends_with("/battlelog"))catalog->observe(battlePlayers(doc));
    return doc;
}
History LiveSearch::history(const Json& data,const string& id){
    auto h=summarize(data,id,o.mode);
    if(catalog)catalog->remember(id,o.mode,h);
    return h;
}
LiveResult LiveSearch::report(Player p,bool partial,string from,int count){
    auto h=history(read("/players/"+url(p.tag)+"/battlelog"),p.tag);
    checkTime(deadline);
    return LiveResult{std::move(p),std::move(h),count,count,partial,std::move(from)};
}
void LiveSearch::retainRosters(vector<Player>& players,int checked,int total,bool partial,string source){
    if(!retry||q.manual||(players.empty()&&!retry->journal))return;
    retry->key=key;retry->checked=checked;retry->total=total;
    retry->partial=partial;retry->source=std::move(source);
    retry->players=std::move(players);
    retry->refresh={};
    throw NeedName("Составы получены. Сверяю ник по новым кадрам без повторных запросов.");
}

optional<LiveResult> LiveSearch::recentEncounter(){
    auto me=tag(o.me);
    Json data;
    if(q.replay&&retry&&retry->journal&&retry->journal->owner==me){
        data=retry->journal->data;
    }else{
        data=read("/players/"+url(me)+"/battlelog");
        if(!data.is(json_type_array))throw Error("API не вернул журнал твоих боёв.");
        if(q.replay&&retry)retry->journal=LiveRetry::Journal{me,data};
    }
    optional<SeenPlayer> restored;
    if(q.requiredBadge){
        vector<SeenPlayer> opponents;
        for(size_t i=0;i<data.size();++i){
            auto row=data.at(i),team=row["team"],enemy=row["opponent"];
            if(team.size()!=1||enemy.size()!=1||fold(team.at(0)["tag"].text())!=fold(me))continue;
            try{opponents.push_back(readPlayer(enemy.at(0),Source::Battle));}
            catch(const Error&){continue;}
        }
        restored=matchEvidence(q,opponents);
        if(!restored)return {};
        if(restored->tag==me)throw NeedName("Тег совпал с собственным тегом.");
        q.name=restored->name;q.names.clear();
        keys.insert(clanKey(restored->clan));
    }
    map<string,Player> candidates;
    auto reversed=Json::array();
    for(size_t i=0;i<data.size();++i){
        auto row=data.at(i),team=row["team"],enemy=row["opponent"];
        if(team.size()!=1||enemy.size()!=1||fold(team.at(0)["tag"].text())!=fold(me))continue;
        auto p=enemy.at(0);
        auto group=clean(p["clan"]["name"].text()),name=clean(p["name"].text());
        if(name.empty()||!keys.contains(clanKey(group))||p["tag"].text().empty())continue;
        auto id=tag(p["tag"].text());
        if(restored&&(restored->tag!=id||nickKey(name)!=nickKey(restored->name)||
           p["clan"]["badgeId"].number()!=q.requiredBadge||
           fold(p["clan"]["tag"].text())!=fold(restored->clanTag)))continue;
        candidates[id]={name,id,group};
        auto other=Json::object();
        other.put("team",enemy);other.put("opponent",team);
        for(auto field:{"battleTime","type","deckSelection"})
            if(!row[field].text().empty())other.put(field,row[field]);
        if(row["gameMode"].is(json_type_object))other.put("gameMode",row["gameMode"]);
        reversed.push(other);
    }
    vector<Player> pool;
    if(restored&&candidates.empty())throw NeedName("Эмблема на повторе отличается от эмблемы в журнале.");
    for(auto& [id,p]:candidates)pool.push_back(p);
    if(auto p=choose(pool,q)){
        if(q.replay){
            try{
                auto h=summarize(reversed,p->tag,o.mode);
                checkTime(deadline);
                if(restored){
                    p->approximate=true;
                    return LiveResult{*p,std::move(h),0,0,true,"Повтор · ник, клан и эмблема сверены с твоим журналом"};
                }
                return LiveResult{*p,std::move(h),0,0,false,"Твой журнал · завершённые встречи с этим игроком"};
            }catch(const Miss&){checkTime(deadline);}
            if(restored)throw NeedName("В журнале нет подходящих карт для этого повтора.");
            return report(*p,false,"Тег найден в твоём журнале");
        }
        if(o.tentative&&nickKey(p->name)==nick&&!nick.empty()){
            auto card=read("/players/"+url(p->tag));
            if(fold(card["tag"].text())==fold(p->tag)&&nickKey(card["name"].text())==nick&&
                card["clan"]["tag"].text().empty()&&card["clan"]["name"].text().empty())
                return report(*p,true,"Без клана · совпадение по прошлой встрече");
        }
    }
    return {};
}

optional<LiveResult> LiveSearch::localCandidate(){
    int requiredBadge=q.requiredBadge;
    bool verifySpelling=requiredBadge!=0;
    if(requiredBadge){
        local=matchEvidence(q,catalog->candidates(q.names));
    }else if(catalog&&o.clanTag.empty()&&!nick.empty()&&(!solo||chars(nick).size()>=3)){
        checkTime(deadline);
        local=catalog->hint(q);
        if(!local&&o.tentative&&!q.manual&&!solo&&chars(visual(nick)).size()>=6){
            requiredBadge=ranks.empty()?0:ranks.front();
            local=spellingHint(q,catalog->candidates({q.name}),requiredBadge>0);
            verifySpelling=local.has_value();
        }
    }
    if(local&&local->tag==o.me)local.reset();
    if(local&&verifySpelling&&retry&&
       (retry->verifiedHints.size()>=2||!retry->verifiedHints.insert(local->tag).second))local.reset();
    if(o.trace&&catalog&&o.clanTag.empty())cout<<(local?"Локальный кандидат · нужна проверка":"В базе нет однозначной пары")<<std::endl;
    if(local&&o.tentative){
        // A stored pair is never evidence of global uniqueness. Verify the
        // current name and clan before spending a request on the battle log.
        optional<SeenPlayer> current;
        int64_t badge=0;
        try{
            auto profile=read("/players/"+url(local->tag));
            badge=profile["clan"]["badgeId"].number();
            if(fold(profile["tag"].text())==fold(local->tag)&&!profile["name"].text().empty()){
                try{current=readPlayer(profile,Source::Profile);}
                catch(const Error&){ /* An incomplete profile cannot confirm a hint. */ }
                if(current)catalog->observe({*current});
            }
        }catch(const NotFound&){ /* The current clan search may still succeed. */ }
        if(verifySpelling){
            if(current&&(!requiredBadge||badge==requiredBadge)&&current->clanTag==local->clanTag&&
               nickKey(current->name)==nickKey(local->name)&&clanKey(current->clan)==clanKey(local->clan)){
                Player p{current->name,current->tag,current->clan,true};
                return report(p,true,requiredBadge?"Вариант OCR · ник, клан и эмблема сверены с профилем":
                    "Вариант OCR · диакритика в названии клана сверена с профилем");
            }
        }else if(current&&nickKey(current->name)==nick&&clanKey(current->clan)==key&&
           (local->clanTag.empty()||current->clanTag==local->clanTag)){
            Player p{current->name,current->tag,current->clan,
                     fold(current->name)!=fold(q.name)||fold(current->clan)!=fold(q.clan)};
            string source="Тег из локальной базы · профиль совпал, возможен тёзка";
            if(!q.replay)if(auto cached=catalog->deck(p.tag,o.mode)){
                checkTime(deadline);
                return LiveResult{p,std::move(cached->h),0,0,true,source,cached->age};
            }
            return report(p,true,source);
        }
        if(o.trace)cout<<"Профиль не подтвердил локальную запись. Продолжаю поиск."<<std::endl;
        local.reset();
    }
    return {};
}

LiveResult LiveSearch::shortClan(){
    if(!o.tentative||!catalog||nick.empty()||!q.pairs.empty())
        throw NeedLabels("Для короткого названия нужен тег клана или --db с --tentative.");
    // /clans?name= rejects short titles. A previously observed member gives
    // us a tag, but both the name and the full roster need a current check.
    auto known=catalog->shortClans(q.clan);
    vector<Player> players;
    set<string> seen;
    int checked=0;
    for(auto& clan:known){
        Json data;
        try{data=read("/clans/"+url(clan.tag));}
        catch(const NotFound&){continue;}
        if(fold(data["tag"].text())!=fold(clan.tag)||clanKey(data["name"].text())!=key)continue;
        auto members=data["memberList"];
        if(!members.is(json_type_array)||!data["members"].is(json_type_int)||
           data["members"].number()!=int64_t(members.size())||!data["paging"]["cursors"]["after"].text().empty())
            continue;
        auto rows=rosterPlayers({clean(data["name"].text()),clan.tag},members);
        if(rows.size()!=members.size())continue;
        ++checked;
        for(auto& p:rows)if(p.tag!=o.me&&seen.insert(p.tag).second)
            players.push_back({p.name,p.tag,p.clan});
        catalog->observe(std::move(rows));
    }
    Query exact=q;
    exact.names.clear(); // Never combine a speculative clan and a fuzzy player.
    const string source="Короткое название · проверены только известные теги кланов";
    if(auto p=choose(players,exact))
        return report(*p,true,source,checked);
    retainRosters(players,checked,int(known.size()),true,source);
    throw NeedLabels("В известных коротких кланах ник не подтверждён. Можно указать --clan-tag.");
}

LiveResult LiveSearch::rankings(){
    if(!o.tentative)throw NeedLabels("Для поиска без клана нужен свой повтор с --me или предварительный режим --tentative.");
    if(nick.empty()||chars(nick).size()<3)throw NeedLabels("Недостаточно символов для поиска без клана.");
    // Search two bounded public boards. They do not enumerate all players.
    map<string,Player> hits;
    int available=0;
    auto collect=[&](size_t,const string& body){
        if(body.empty())return false;
        auto data=Json::parse(body),rows=data["items"];
        if(!rows.is(json_type_array))throw Miss("Рейтинг игроков недоступен.");
        ++available;
        if(catalog)catalog->observe(rankedPlayers(rows));
        for(size_t k=0;k<rows.size();++k){
            auto row=rows.at(k);
            if(!row["clan"]["tag"].text().empty()||!row["clan"]["name"].text().empty())continue;
            auto name=clean(row["name"].text());
            if(nickKey(name)!=nick||row["tag"].text().empty())continue;
            auto id=tag(row["tag"].text());
            if(id!=o.me)hits[id]={name,id,"",fold(name)!=fold(q.name)};
        }
        return false;
    };
    vector<string> boards={"/locations/global/pathoflegend/players?limit=1000",
                           "/locations/global/rankings/players?limit=1000"};
    if(batch){
        PriorityRequest none;
        batch(boards,deadline,collect,none);
    }else for(size_t i=0;i<boards.size();++i){checkTime(deadline);collect(i,fetch(boards[i],deadline));}
    checkTime(deadline);
    if(!available)throw Miss("Оба рейтинга недоступны. Для своих повторов укажи --me.");
    if(hits.size()>1)throw Ambiguous("В рейтингах несколько игроков без клана с этим именем.");
    if(hits.empty())throw NeedLabels("Нет совпадения без клана в доступных данных. Для своих повторов укажи --me '#СВОЙТЕГ'.");
    auto p=hits.begin()->second;
    auto profile=read("/players/"+url(p.tag));
    if(fold(profile["tag"].text())!=fold(p.tag)||nickKey(profile["name"].text())!=nick||
       !profile["clan"]["tag"].text().empty()||!profile["clan"]["name"].text().empty())
        throw Miss("Профиль не подтвердил ник и отсутствие клана.");
    return report(p,true,"Без клана · совпадение в рейтинге");
}

void LiveSearch::discoverClans(){
    set<string> known;
    const auto visibleClan=visual(q.clan);
    const bool allowDecoration=!q.manual&&!nick.empty()&&chars(visibleClan).size()>=3;
    auto append=[&](const Json& j){
        auto name=clean(j["name"].text());
        if(name.empty())return;
        if(o.clanTag.empty()&&!keys.contains(clanKey(name))&&!(allowDecoration&&visual(name)==visibleClan))return;
        auto id=tag(j["tag"].text());
        if(!known.insert(id).second)return;
        auto badge=std::find(ranks.begin(),ranks.end(),j["badgeId"].number());
        int priority=int(badge-ranks.begin());
        list.push_back({name,id,priority,fold(name)==fold(q.clan),j["donationsPerWeek"].number()>0,
                       j["clanScore"].number(),j["members"].number()});
    };
    if(!o.clanTag.empty()){
        auto j=read("/clans/"+url(tag(o.clanTag)));
        if(tag(j["tag"].text())!=tag(o.clanTag))throw Error("API вернул другой тег клана.");
        append(j);
        auto members=j["memberList"];
        if(members.is(json_type_array)&&j["members"].is(json_type_int)&&
           j["members"].number()==int64_t(members.size())&&j["paging"]["cursors"]["after"].text().empty())
            included=members;
    }else{
        // A single large page usually saves several round trips. Honor all returned cursors.
        // On HTTP 400 retry the same search once with the older page size.
        set<string> queried;
        auto search=[&](const string& text,int pages){
            if(!queried.insert(fold(text)).second)return;
            if(o.trace)cout<<"Поиск клана «"<<text<<"»"<<std::endl;
            string base="/clans?name="+url(text)+"&limit=";
            int limit=400;
            string cursor;
            set<string> seen;
            for(int page=0;page<pages;page++){
                Json data;
                try{data=read(base+to_string(limit)+(cursor.empty()?"":"&after="+url(cursor)));}
                catch(const BadQuery&){
                    if(page||limit!=400)throw;
                    limit=50;data=read(base+"50");
                }
                auto rows=data["items"];
                if(!rows.is(json_type_array))throw Error("API не вернул список кланов.");
                for(size_t i=0;i<rows.size();i++)append(rows.at(i));
                cursor=data["paging"]["cursors"]["after"].text();
                if(cursor.empty())break;
                if(!seen.insert(cursor).second)throw Miss("API повторил страницу. Игрок не подтверждён.");
                if(page+1==pages||(!list.empty()&&deadline-now()<.40)){
                    more=true;break;
                }
            }
        };
        for(auto& label:labels)for(auto& text:spellings(label))search(text,8);
        // API text search is sensitive to missing spaces. A selective prefix
        // can retrieve "North Star" for "NorthStar". The full normalized
        // clan name still has to pass append() before any roster is probed.
        if(list.empty()&&!q.manual&&!nick.empty()&&labels.size()==1&&deadline-now()>.5){
            auto compact=chars(letters(q.clan));
            if(compact.size()>=6&&std::count(q.clan.begin(),q.clan.end(),' ')>=2)
                search(utf8(compact),2);
            if(compact.size()>=8&&utf8(compact)==q.clan){
                auto length=min(size_t(6),compact.size()/2);
                search(utf8(compact.substr(0,length)),2);
                if(list.empty()&&deadline-now()>.5)search(utf8(compact.substr(compact.size()-length)),2);
            }
        }
    }
    if(list.empty())throw NeedLabels("По прочитанному названию нет подходящих кланов.");
    // The badge and clan activity only change the order of network requests.
    // They never identify a player, and never exclude a clan.
    std::stable_sort(list.begin(),list.end(),[&](auto& a,auto& b){
        auto priority=[&](auto& c){
            return std::tuple(local&&c.id!=local->clanTag,c.emblem,!c.same,!c.active,
                              -max(int64_t(0),c.score),-max(int64_t(0),c.members));
        };
        return priority(a)<priority(b);
    });
    if(o.trace)cout<<"Кланов для проверки — "<<list.size()<<(more?"+":"")
                   <<" · возможных эмблем — "<<ranks.size()<<std::endl;
    if(more&&!o.tentative)throw Miss("Выдача кланов неполная. Точного ответа за это время нет.");
    if(!o.tentative&&list.size()>rosterWidth&&double(list.size()-rosterWidth)*rosterSpacing>=deadline-now())
        throw Miss("Все "+to_string(list.size())+" составов не укладываются в лимит. Приблизительный режим — --tentative.");
}

LiveResult LiveSearch::probeRosters(){
    vector<Player> players;
    int checked=0;
    set<string> ids;
    optional<Player> match;
    optional<History> fastHistory;
    auto look=visual(q.name);
    bool fuzzy=false;
    size_t compared=0;
    auto checkIdentity=[&]{
        if(fuzzy){
            auto candidate=choose(players,q);
            if(!candidate||candidate->tag!=match->tag)
                throw Ambiguous("Уточнение составов изменило выбор игрока.");
        }
        if(match&&!look.empty()){
            while(compared<players.size()){
                auto& p=players[compared++];
                if(p.tag!=match->tag&&visual(p.name)==look)
                    throw Ambiguous("В проверенных составах есть визуально одинаковые ники.");
            }
        }
    };
    auto inspect=[&](size_t i,const Json& members){
        size_t firstNew=players.size();
        auto& clan=list.at(i);
        if(catalog)catalog->observe(rosterPlayers({clan.name,clan.id},members));
        ++checked;
        for(size_t k=0;k<members.size();k++){
            auto row=members.at(k);
            string id=tag(row["tag"].text()),name=clean(row["name"].text());
            if(name.empty())throw Error("Участник без имени в ответе API.");
            if(id==o.me||!ids.insert(id).second)continue;
            players.push_back({name,id,clan.name,fold(clan.name)!=fold(q.clan)});
            if(!nick.empty()&&nickKey(name)==nick){
                if(match)throw Ambiguous("Ник повторяется у разных игроков. Пропускаю.");
                match=players.back();
                match->approximate|=fold(name)!=fold(q.name);
            }
        }
        // Uncertain OCR should not remain frozen throughout a long search.
        // Re-evaluate the visited rosters as well when the reading changes.
        bool changed=false;
        if(!match&&retry&&retry->refresh&&checked<int(list.size())&&deadline-now()>.5&&
           (checked==3||checked==8||checked==15||checked==24||checked%16==0)){
            auto fresh=retry->refresh();
            if(fresh&&!q.manual&&o.clanTag.empty()&&!nick.empty()&&fresh->replay==q.replay&&
               !fresh->clan.empty()&&!keys.contains(clanKey(fresh->clan))&&nickKey(fresh->name)==nick)
                throw NeedLabels("На новых кадрах подтверждён другой клан. Прерываю старый поиск.");
            if(fresh&&fresh->pairs.empty()&&fresh->replay==q.replay&&clanKey(fresh->clan)==key&&
               coherent(*fresh)&&(!fresh->name.empty()||fresh->names.size()>=3)){
                changed=nickKey(fresh->name)!=nick||fresh->names!=q.names;
                q=*fresh;nick=nickKey(q.name);look=visual(q.name);
                if(changed&&o.trace)cout<<"Повторное чтение ника · проверяю уже полученные составы."<<std::endl;
            }
        }
        if(!match&&checked<int(list.size())&&(changed||(o.tentative&&!q.manual&&q.names.size()>=3))){
            // Do the expensive full comparison only on new evidence or a
            // plausible local hit. Never accept a local hit without checking all.
            bool possible=changed;
            if(!possible&&players.size()>firstNew){
                vector<Player> added(players.begin()+firstNew,players.end());
                possible=bool(choose(added,q));
            }
            if(possible)if(auto p=choose(players,q)){
                match=*p;fuzzy=nickKey(p->name)!=nick;look=visual(p->name);
            }
        }
        // For four clans keep the last check running alongside the log.
        // The tentative result can be shown before that check finishes.
        return o.tentative&&match&&(list.size()>4||more);
    };
    if(included.is(json_type_array)){
        if(o.trace)cout<<"Полный состав получен вместе с кланом."<<std::endl;
        inspect(0,included);
    }else{
        vector<string> paths;
        for(auto& clan:list)paths.push_back("/clans/"+url(clan.id)+"/members");
        // Preserve a slice of the same global deadline for the player's battle log.
        double reserve=std::clamp(slowest*1.25,.30,.90);
        double cutoff=list.size()>1?deadline-min(reserve,max(0.,deadline-now())*.35):deadline;
        PriorityRequest priority;
        priority.allowPartial=o.tentative;
        auto consume=[&](size_t i,const string& body){
            checkTime(match&&o.tentative?deadline:cutoff);
            if(body.empty()&&o.tentative)return false;
            auto doc=Json::parse(body),members=doc["items"];
            if(!members.is(json_type_array)||!doc["paging"]["cursors"]["after"].text().empty())
                throw Miss("Состав клана неполный. Результат пропущен.");
            bool stopProbing=inspect(i,members);
            if(match&&batch&&priority.path.empty()&&checked<int(list.size())){
                checkIdentity();
                priority.path="/players/"+url(match->tag)+"/battlelog";
                priority.deadline=deadline;
                priority.ready=[&](const string& bytes){
                    checkTime(deadline);
                    checkIdentity();
                    auto log=Json::parse(bytes);
                    if(catalog)catalog->observe(battlePlayers(log));
                    fastHistory=history(log,match->tag);
                    checkTime(deadline);
                    if(preview&&o.tentative&&checked<int(list.size()))
                        preview({*match,*fastHistory,checked,int(list.size()),true});
                };
            }else if(match)checkIdentity();
            return stopProbing;
        };
        if(batch){
            try{batch(paths,cutoff,consume,priority);}
            catch(const Miss&){
                if(o.trace)cout<<"К остановке получено составов — "<<checked<<"/"<<list.size()<<std::endl;
                throw;
            }
        }
        else{
            double next=0;
            for(size_t i=0;i<paths.size();++i){
                if(next>=cutoff)break;
                if(now()<next)std::this_thread::sleep_for(std::chrono::duration<double>(next-now()));
                checkTime(cutoff);
                if(i+1>=rosterWidth)next=now()+rosterSpacing;
                string body;
                try{body=fetch(paths[i],cutoff);}
                catch(const NotFound&){if(!o.tentative)throw;}
                if(consume(i,body))break;
            }
        }
    }
    bool incomplete=more||checked!=int(list.size());
    if(o.trace)cout<<"Проверено составов — "<<checked<<"/"<<list.size()<<(more?"+":"")<<std::endl;
    if(incomplete&&!o.tentative)
        throw Miss("Проверено "+to_string(checked)+" из "+to_string(list.size())+(more?"+":"")+
                   " составов. За отведённое время игрок не подтверждён.");
    checkIdentity();
    if(!match&&!incomplete)match=choose(players,q);
    if(!match)retainRosters(players,checked,int(list.size()),incomplete);
    if(!match)throw Miss("В проверенных составах ник не подтверждён.");
    auto h=fastHistory?std::move(*fastHistory):history(read("/players/"+url(match->tag)+"/battlelog"),match->tag);
    checkTime(deadline);
    return {*match,std::move(h),checked,int(list.size()),incomplete};
}
}
LiveResult lookupLive(const Options& o,const Query& initial,const vector<int>& ranks,
                      double deadline,const TimedFetch& fetch,const BatchFetch& batch,const PublishLive& preview,
                      LiveRetry* retry,PlayerCatalog* catalog){
    return LiveSearch(o,initial,ranks,deadline,fetch,batch,preview,retry,catalog).run();
}
}
