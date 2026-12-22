#include "search.hpp"
#include "index.hpp"
#include <numeric>
#include <sstream>
namespace dl {
static int distance(const std::u32string& a,const std::u32string& b){
    return rowDistance(a,b);
}
static double similarity(std::u32string a,std::u32string b){
    auto compare=[](auto& u,auto& v){
        auto n=max(u.size(),v.size());
        return n?1.-double(distance(u,v))/n:0.;
    };
    double score=compare(a,b);
    a.erase(std::unique(a.begin(),a.end()),a.end());
    b.erase(std::unique(b.begin(),b.end()),b.end());
    return max(score,.96*compare(a,b));
}
static string common(const vector<string>& vs,int need){
    map<string,int> votes;
    int best=0;
    string out;
    for(auto& v:vs)if(int n=++votes[fold(v)];n>best){best=n;out=v;}
    return best>=need?out:"";
}
optional<Query> Tracker::add(const Reading& r,double stamp,bool allowClanOnly){
    while(!rows.empty()&&stamp-rows.front().first>10)rows.pop_front();
    if(r.seconds<0||(r.clan.empty()&&(!r.nameOnly||r.name.empty())))return {};
    if(!rows.empty()){
        auto& [when,p]=rows.back();
        if(stamp-when>5||r.replay!=p.replay||r.seconds>p.seconds+2||
           p.seconds-r.seconds>max(6.,4*(stamp-when)+2))rows.clear();
    }
    rows.emplace_back(stamp,r);
    if(rows.size()>9)rows.pop_front();
    if(rows.size()<3)return {};
    Query q;
    q.replay=r.replay;
    if(r.clan.empty()){
        map<string,int> votes;
        for(auto& [ts,p]:rows){
            if(!p.nameOnly||!p.clan.empty()||p.name.empty())continue;
            ++votes[nickKey(p.name)];q.names.push_back(p.name);
        }
        // A single missed clan line must not turn a normal battle into a
        // clanless lookup. Require three consecutive readable name-only frames.
        if(!rows[rows.size()-2].second.nameOnly||!rows[rows.size()-3].second.nameOnly||
           q.names.size()<3||votes[nickKey(r.name)]<2||
           votes[nickKey(r.name)]*2<=int(q.names.size()))return {};
        q.name=r.name;
        return q;
    }
    vector<string> labels;
    for(auto& it:rows)labels.push_back(it.second.clan);
    q.clan=common(labels,labels.size()/2+1);
    if(q.clan.empty()){
        map<string,vector<string>> groups;
        for(auto& label:labels)groups[clanKey(label)].push_back(label);
        for(auto& [key,group]:groups)if(key.size()>=3&&group.size()>=3&&group.size()>labels.size()/2)
            q.clan=common(group,1);
    }
    if(q.clan.empty()){
        // No majority in a three-pass cycle. Require repeated, complete pairs.
        if(rows.size()<6)return {};
        map<pair<string,string>,int> counts;
        set<string> names;
        for(auto& [ts,p]:rows){
            if(p.name.empty())continue;
            if(++counts[{fold(p.name),fold(p.clan)}]==2){
                q.pairs.emplace_back(p.name,p.clan);
                names.insert(visual(p.name));
            }
        }
        if(q.pairs.empty()||q.pairs.size()>3||names.size()!=1||
          counts[{fold(r.name),fold(r.clan)}]<2)return {};
        q.name=q.pairs[0].first;q.clan=q.pairs[0].second;
        return q;
    }
    if(clanKey(r.clan)!=clanKey(q.clan)&&
       (clanKey(q.clan).size()<5||distance(chars(clanKey(r.clan)),chars(clanKey(q.clan)))!=1))return {};
    for(auto& [ts,p]:rows){
        if(!p.clan.empty()&&(fold(p.clan)==fold(q.clan)||(!clanKey(q.clan).empty()&&clanKey(p.clan)==clanKey(q.clan)))){
            if(!p.name.empty())q.names.push_back(p.name);
        }
        if(fold(p.clan)!=fold(q.clan)&&(clanKey(p.clan)==clanKey(q.clan)||
           (chars(clanKey(q.clan)).size()>=5&&distance(chars(clanKey(p.clan)),chars(clanKey(q.clan)))==1)))
            q.alternatives.push_back(p.clan);
    }
    if(allowClanOnly&&q.names.size()<2&&q.replay&&fold(r.clan)==fold(q.clan))return q;
    if(q.names.size()<2)return {};
    q.name=common(q.names,q.names.size()/2+1);
    if(q.name.empty()){
        map<string,int> compact;
        for(auto& v:q.names)++compact[nickKey(v)];
        for(auto i=q.names.rbegin();i!=q.names.rend();++i)
            if(compact[nickKey(*i)]>int(q.names.size()/2)){q.name=*i;break;}
    }
    if(q.name.empty()&&q.names.size()<3)return {};
    if(clanKey(r.clan)!=clanKey(q.clan)&&(q.name.empty()||fold(r.name)!=fold(q.name)))return {};
    if(!q.name.empty()&&visual(r.name)!=visual(q.name)&&
       similarity(chars(visual(r.name)),chars(visual(q.name)))<.6)return {};
    return q;
}

optional<Player> choose(const vector<Player>& players,const Query& q,const Snapshot* prepared){
    vector<Player> exact;
    if(prepared){
        if(&prepared->players!=&players||prepared->features.size()!=players.size()||prepared->key!=clanKey(q.clan))
            throw Error("Несовместимый поисковый индекс.");
        if(auto p=prepared->exact(q.name)){
            p->approximate=fold(p->clan)!=fold(q.clan);return p;
        }
    }else if(!q.name.empty()){
        auto requested=nickKey(q.name);
        for(auto& p:players)if(nickKey(p.name)==requested)exact.push_back(p);
    }
    if(exact.size()>1)throw Ambiguous("Ник совпал у нескольких игроков. Нужен игровой тег.");
    if(exact.size()==1){
        if(!q.manual&&!visual(q.name).empty())for(auto& p:players)
            if(p.tag!=exact[0].tag&&visual(p.name)==visual(exact[0].name))
                throw Ambiguous("Ники выглядят одинаково. Нужен игровой тег.");
        exact[0].approximate=fold(q.clan)!=fold(exact[0].clan)||fold(q.name)!=fold(exact[0].name);
        return exact[0];
    }
    if(q.manual||q.names.size()<3)return {};
    // If an emoji or ornament was dropped, recover the original string from
    // the roster. A single ideograph or punctuation alone is not enough.
    if(!q.name.empty()){
        auto key=visual(q.name);
        auto u=chars(key);
        bool cjk=std::any_of(u.begin(),u.end(),[](char32_t c){
            return (c>=0x3040&&c<=0x30ff)||(c>=0x3400&&c<=0x9fff)||(c>=0xac00&&c<=0xd7af);
        });
        if(u.size()>=(cjk?2u:3u)&&std::count_if(q.names.begin(),q.names.end(),
             [&](auto& n){return visual(n)==key;})>=3){
            optional<Player> decorated;
            for(size_t k=0;k<players.size();++k){
                auto& p=players[k];
                if(prepared?prepared->features[k].full!=u:(visual(p.name)!=key||clanKey(p.clan)!=clanKey(q.clan)))continue;
                if(decorated)throw Ambiguous("Несколько ников отличаются знаками. Нужен игровой тег.");
                decorated=p;
            }
            if(decorated){decorated->approximate=true;return decorated;}
        }
    }
    // Never combine a speculative clan and a speculative player.
    vector<std::u32string> seen;
    for(auto& n:q.names)seen.push_back(chars(visual(n)));
    size_t need=max(size_t(2),(seen.size()+1)/2);
    vector<NamePattern> patterns;
    patterns.reserve(seen.size());
    for(auto& s:seen)patterns.emplace_back(s);
    struct Choice {size_t pos;double mean,best,low,recent;size_t variants;};
    vector<Choice> rank;rank.reserve(players.size());
    vector<double> scores(patterns.size());
    const auto target=clanKey(q.clan);
    for(size_t k=0;k<players.size();++k){
        auto& p=players[k];
        if(!prepared&&clanKey(p.clan)!=target)continue;
        optional<NameKey> temp;
        if(!prepared)temp.emplace(p.name);
        auto& name=prepared?prepared->features[k]:*temp;
        if(name.full.empty())continue;
        size_t variants=0;
        for(size_t j=0;j<patterns.size();++j){
            scores[j]=patterns[j].similarity(name);
            if(scores[j]>=.74&&std::find(seen.begin(),seen.begin()+j,seen[j])==seen.begin()+j)++variants;
        }
        double recent=max(scores.back(),scores[scores.size()-2]);
        std::sort(scores.rbegin(),scores.rend());
        double mean=std::accumulate(scores.begin(),scores.begin()+need,0.)/need;
        rank.push_back({k,mean,scores[0],scores[need-1],recent,variants});
    }
    if(rank.empty())return {};
    std::partial_sort(rank.begin(),rank.begin()+min(size_t(2),rank.size()),rank.end(),[](auto& a,auto& b){return a.mean>b.mean;});
    auto& w=rank[0];
    if(w.mean<.82||w.best<.88||w.low<.74||w.recent<.74)return {};
    auto player=players[w.pos];
    auto winner=chars(visual(player.name));
    int same=std::count(seen.begin(),seen.end(),winner);
    if((winner.size()<6||w.variants<2)&&!(winner.size()>=5&&same>=2))return {};
    if(rank.size()>1&&w.mean-rank[1].mean<=.120001)
        throw Ambiguous("Два похожих игрока. Сверь состав по тегу клана.");
    Myers closest(winner);
    for(size_t i=1;i<rank.size();++i){
        auto pos=rank[i].pos;
        auto tooClose=[&](const Glyphs& other){
            return std::abs(int(winner.size())-int(other.size()))<=1&&closest.distance(other)<=1;
        };
        if(prepared?tooClose(prepared->features[pos].full):tooClose(chars(visual(players[pos].name))))
            throw Ambiguous("Слишком близкие ники в составе. Нужен тег.");
    }
    player.approximate=true;
    return player;
}

Json Api::get(const string& path,bool cached){
    double t=now();
    double delay=0;
    if(cached){
        std::lock_guard guard(lock);
        auto it=cache.find(path);
        if(it!=cache.end()&&it->second.first>t)return Json::parse(it->second.second);
        // Only pace real roster requests. A hit in the cache can return immediately.
        if(path.find("/members")!=string::npos){
            double slot=max(t,nextRoster);
            nextRoster=slot+.09;
            delay=slot-t;
        }
    }
    if(delay>0)std::this_thread::sleep_for(std::chrono::duration<double>(delay));
    if(stop)throw Error("Остановлено.");
    auto data=fetch(path);
    Json result=Json::parse(data);
    if(cached){
        std::lock_guard guard(lock);
        if(cache.size()>=256)cache.erase(cache.begin());
        cache[path]={now()+45,std::move(data)};
    }
    return result;
}
vector<Json> Api::pages(const string& base,int limit,bool* partial){
    vector<Json> out;
    string path=base;
    set<string> seen;
    for(int i=0;i<limit;++i){
        auto data=get(path);
        auto rows=data["items"];
        if(!rows.is(json_type_array))throw Error("API не вернул список. Результат неполный.");
        for(size_t k=0;k<rows.size();++k)out.push_back(rows.at(k));
        string cursor=data["paging"]["cursors"]["after"].text();
        if(cursor.empty())return out;
        if(!seen.insert(cursor).second)throw Ambiguous("API повторил курсор. Не все страницы доступны.");
        path=base+(base.find('?')==base.npos?"?":"&")+"after="+url(cursor);
    }
    if(partial){*partial=true;return out;}
    throw Ambiguous("Достигнут предел страниц API. Уточни название или добавь --clan-tag '#ТЕГ'.");
}
vector<Clan> Api::clans(const string& label,const vector<string>& extra){
    if(!opts.clanTag.empty()){
        string key=tag(opts.clanTag);
        auto j=get("/clans/"+url(key));
        if(j["name"].text().empty()||tag(j["tag"].text())!=key)throw Error("Не удалось проверить тег клана.");
        return {{clean(j["name"].text()),key}};
    }
    string base=clean(label);
    if(base.empty()||chars(base).size()>100)throw Miss("Проверь длину названия клана.");
    if(chars(base).size()<3)throw Miss("Короткое название. Для своего повтора укажи --me, для известного клана — --clan-tag.");
    vector<string> terms;
    auto add=[&](string v){
        v=clean(v);
        if(chars(v).size()>=3&&std::find(terms.begin(),terms.end(),v)==terms.end())terms.push_back(v);
    };
    for(auto& x:spellings(base))add(x);
    set<string> keys{clanKey(base)};
    for(auto& x:extra){
        if(keys.size()>=3)break;
        if(visual(x)==visual(base)||(chars(visual(base)).size()>=5&&
           distance(chars(visual(base)),chars(visual(x)))==1)){
            keys.insert(clanKey(x));add(x);
        }
    }
    size_t full=terms.size();
    add(letters(base));
    auto v=chars(letters(base));
    if(v.size()>=8){
        add(utf8(v.substr(0,v.size()/2)));
        add(utf8(v.substr(v.size()/2)));
    }
    // A word in the original script can recover decorative characters and spacing.
    std::istringstream words(base);
    string word,longest;
    while(words>>word)if(chars(word).size()>chars(longest).size())longest=word;
    if(chars(longest).size()>=4)add(longest);
    map<string,Clan> matches,decorated;
    set<string> seen;
    size_t count=0;
    int queries=0;
    string original=fold(base);
    size_t index=0;
    bool incomplete=false;
    for(auto& term:terms){
        ++index;
        if(index>full&&(!matches.empty()||!decorated.empty()))break;
        if(!seen.insert(fold(term)).second)continue;
        if(queries>=6)break;
        ++queries;
        if(opts.trace)cout<<"Запрос клана «"<<term<<"»"<<hexpoints(term)<<std::endl;
        bool partial=false;
        auto data=pages("/clans?name="+url(term)+"&limit=50",index<=full?8:2,&partial);
        if(partial){
            incomplete=true;
            if(opts.trace)cout<<"Достигнут предел страниц по «"<<term<<"».\n";
        }
        count+=data.size();
        if(opts.trace)cout<<"Строк API — "<<data.size()<<std::endl;
        int examples=0;
        for(auto& j:data){
            string n=clean(j["name"].text());
            bool exact=fold(n)==original;
            bool similar=!n.empty()&&keys.count(clanKey(n));
            if(!exact&&!similar){
                if(chars(visual(base)).size()>=3&&visual(n)==visual(base)){
                    auto id=tag(j["tag"].text());
                    decorated[id]={n,id};
                }
                if(opts.trace&&examples++<3)cout<<"  близкий результат «"<<n<<"»"<<hexpoints(n)<<'\n';
                continue;
            }
            auto id=tag(j["tag"].text());
            matches[id]={n,id};
        }
    }
    if(matches.empty()&&!decorated.empty()){
        if(opts.trace)cout<<"Кандидаты отличаются оформлением. Нужен точный ник.\n";
        matches=std::move(decorated);
    }
    if(incomplete){
        string info="API вернул неполный список. Совпадений на просмотренных страницах — "+
            to_string(matches.size())+". Для точного поиска укажи --clan-tag '#ТЕГ'.";
        if(opts.cmd!="clans"||matches.empty())throw Ambiguous(info);
        cout<<info<<std::endl;
    }
    if(matches.empty())throw Miss("API не подтвердил название «"+base+"». Запросов — "+
        to_string(queries)+", строк — "+to_string(count)+". Проверь ./decklens clans или --clan-tag.");
    vector<Clan> result;
    for(auto& [id,c]:matches)result.push_back(c);
    return result;
}
vector<Player> Api::members(const Clan& clan){
    vector<Player> players;
    for(auto& j:pages("/clans/"+url(clan.tag)+"/members",3))
        players.push_back({clean(j["name"].text()),tag(j["tag"].text()),clan.name});
    return players;
}
vector<Player> Api::roster(const vector<Clan>& clans){
    if(clans.size()>400)throw Ambiguous("Более 400 кланов. Уточни --clan-tag или добавь --me для своих повторов.");
    if(clans.size()>128&&!index)throw Ambiguous("Более 128 кланов. Подготовь индекс через warm и запусти watch --fast.");
    if(clans.empty())return {};
    if(clans.size()>32)cout<<"Проверяю составы "<<clans.size()<<" кланов. Дождусь всех ответов."<<std::endl;
    // Keep at most four connections open and reuse them across the entire scan.
    // Do not pick the first matching player. Another clan can have the same nick.
    vector<vector<Player>> results(clans.size());
    std::atomic<size_t> next{0};
    std::atomic<size_t> completed{0};
    std::atomic<bool> failed{false};
    auto work=[&]{
        try{
            while(!failed&&!stop){
                auto i=next.fetch_add(1);
                if(i>=clans.size())break;
                results[i]=members(clans[i]);
                auto n=++completed;
                if(index&&clans.size()>32&&(n%50==0||n==clans.size()))
                    cout<<"Получено составов — "<<n<<"/"<<clans.size()<<std::endl;
            }
        }catch(...){failed=true;throw;}
    };
    if(clans.size()==1)work();
    else{
        vector<std::future<void>> tasks;
        for(size_t i=0;i<min(size_t(4),clans.size());++i)
            tasks.push_back(std::async(std::launch::async,work));
        for(auto& task:tasks)task.get();
    }
    if(stop)throw Error("Остановлено.");
    vector<Player> out;
    set<string> found;
    for(auto& group:results)for(auto& p:group)if(found.insert(p.tag).second)out.push_back(std::move(p));
    if(opts.trace)cout<<"Проверено кланов — "<<clans.size()<<" · игроков — "<<out.size()<<std::endl;
    return out;
}
std::shared_ptr<const Snapshot> Api::warm(const string& label){
    if(!index||!opts.clanTag.empty())throw Error("Для warm укажи название клана без --clan-tag.");
    if(!opts.refresh)if(auto existing=index->get(label))return existing;
    auto list=clans(label);
    for(auto& c:list)if(clanKey(c.name)!=clanKey(label))
        throw Miss("Есть только похожие названия. Проверь точное написание через clans.");
    auto players=roster(list);
    return index->publish(label,int(list.size()),std::move(players));
}
Form formOf(const Json& card){
    Form f;
    f.id=card["id"].number();
    auto level=card["evolutionLevel"];
    auto n=level.number();
    if(level.is(json_type_int))f.kind=n>=0&&n<=2?int(n):3;
    else if(level.dump()!="null")f.kind=3;
    auto urls=card["iconUrls"];
    if(f.kind==1)f.image=urls["evolutionMedium"].text();
    if(f.kind==2)f.image=urls["heroMedium"].text();
    if(f.image.empty())f.image=urls["medium"].text();
    return f;
}
vector<Encounter> Api::encounters(const string& owner,const string& clan){
    auto me=tag(owner);
    auto data=get("/players/"+url(me)+"/battlelog");
    if(!data.is(json_type_array))throw Error("API не вернул журнал боёв.");
    vector<Encounter> rows;
    string key=clanKey(clan);
    if(key.empty())throw Miss("Нужно название клана.");
    for(size_t i=0;i<data.size();++i){
        auto a=data.at(i)["team"],b=data.at(i)["opponent"];
        if(a.size()!=1||b.size()!=1||fold(a.at(0)["tag"].text())!=fold(me))continue;
        auto other=b.at(0);
        auto name=other["clan"]["name"].text();
        if(name.empty()||clanKey(name)!=key)continue;
        auto id=tag(other["tag"].text());
        Encounter row;
        row.opponent={clean(other["name"].text()),id,clean(name)};
        row.time=clean(data.at(i)["battleTime"].text());
        auto ct=other["clan"]["tag"].text();
        if(!ct.empty())row.clanTag=tag(ct);
        auto cards=other["cards"];
        if(cards.size()==8){
            for(size_t j=0;j<8;++j){
                auto card=clean(cards.at(j)["name"].text());
                if(card.empty()){row.cards.clear();row.forms.clear();break;}
                row.forms.push_back(formOf(cards.at(j)));
                row.cards.push_back(card);
            }
        }
        rows.push_back(std::move(row));
    }
    std::stable_sort(rows.begin(),rows.end(),[](auto& a,auto& b){return a.time>b.time;});
    return rows;
}
optional<Player> Api::recent(const Query& q){
    if(!q.replay||opts.me.empty()||!opts.clanTag.empty())return {};
    auto rows=encounters(opts.me,q.clan);
    vector<Player> p;
    set<string> ids;
    for(auto& row:rows)if(ids.insert(row.opponent.tag).second)p.push_back(row.opponent);
    auto best=choose(p,q);
    if(best)cout<<"Соперник найден в журнале твоих боёв.\n";
    else if(!rows.empty()){
        cout<<"В журнале есть бои с таким кланом. Ник на экране пока не подтверждён.\n";
        for(size_t i=0;i<min(size_t(3),rows.size());++i)cout<<rows[i].description()<<'\n';
        throw NeedName("Жду более чёткое чтение ника. Уведомление не отправлено.");
    }
    return best;
}
bool coherent(const Query& q){
    if(q.manual||!q.name.empty())return true;
    for(size_t i=0;i<q.names.size();++i){
        auto a=chars(visual(q.names[i]));
        if(a.size()<5)continue;
        for(size_t j=0;j<i;++j){
            auto b=chars(visual(q.names[j]));
            if(b.size()>=5&&similarity(a,b)>=.72)return true;
        }
    }
    return false;
}
Player Api::resolve(const Query& q){
    if(!q.pairs.empty()){
        map<string,Player> choices;
        for(auto& [n,c]:q.pairs){
            Query one;one.name=n;one.clan=c;one.manual=true;
            try{auto p=resolve(one);choices[p.tag]=p;}
            catch(const Ambiguous&){throw;}
            catch(const Miss&){}
        }
        if(choices.size()!=1)throw Ambiguous("Повторяющиеся варианты не определяют одного игрока.");
        return choices.begin()->second;
    }
    if(auto p=recent(q))return *p;
    if(q.name.empty()&&q.names.size()<2)
        throw NeedName("В журнале совпадений пока нет. Жду читаемый ник.");
    bool canIndex=index&&opts.clanTag.empty()&&q.pairs.empty();
    if(canIndex){
        if(auto local=index->get(q.clan)){
            if(auto p=local->exact(q.name)){
                p->approximate=fold(p->clan)!=fold(q.clan);
                return *p;
            }
            if(q.alternatives.empty()){
                if(auto p=choose(local->players,q,local.get()))return *p;
                throw Miss("В локальном индексе не удалось подтвердить ник. Для обновления — warm с флагом --refresh.");
            }
        }
    }
    auto list=clans(q.clan,q.name.empty()?vector<string>{}:q.alternatives);
    if(list.size()>32&&!coherent(q))
        throw NeedName("Кланов — "+to_string(list.size())+". Чтения ника расходятся. Жду следующий кадр. Для своего повтора добавь --me '#СВОЙТЕГ'.");
    auto players=roster(list);
    if(canIndex&&std::all_of(list.begin(),list.end(),[&](const Clan& c){
            return clanKey(c.name)==clanKey(q.clan);
        })){
        try{index->publish(q.clan,int(list.size()),players);}
        catch(const Error& e){cerr<<"Индекс не записан — "<<e.what()<<std::endl;}
    }
    if(auto p=choose(players,q))return *p;
    for(size_t i=0;i<min(size_t(6),list.size());++i)
        cout<<"  "<<list[i].tag<<"  «"<<list[i].name<<"»\n";
    string hint=list.size()==1?" Проверь ./decklens members '"+list[0].tag+"'.":"";
    throw Miss("Кланов — "+to_string(list.size())+", игроков — "+to_string(players.size())+
               ". Ник не подтверждён."+hint);
}

bool validMode(const string& mode){
    return mode=="auto"||mode=="classic"||mode=="pvp"||mode=="pathoflegend";
}

// "trail" covers many unrelated events. Only the two known 1v1 rulesets
// played with a collection deck belong in these statistics.
static string battleMode(const Json& battle){
    auto type=fold(battle["type"].text());
    auto deck=fold(battle["deckSelection"].text());
    if(!deck.empty()&&deck!="collection")return {};
    if(type=="pvp"||type=="pathoflegend")return type;
    if(type!="trail"||deck!="collection")return {};
    auto mode=battle["gameMode"];
    auto name=fold(mode["name"].text());
    auto id=mode["id"].number();
    if(name=="showdown_friendly"||(name.empty()&&id==72000065))return "classic";
    if(name=="ladder"||(name.empty()&&id==72000006))return "pvp";
    return {};
}

History summarize(const Json& log,const string& player,const string& mode){
    if(!log.is(json_type_array))throw Error("API вернул неверный формат журнала.");
    const auto id=tag(player);
    vector<Json> battles;
    for(size_t i=0;i<log.size();++i)battles.push_back(log.at(i));
    std::stable_sort(battles.begin(),battles.end(),[](auto& a,auto& b){
        return a["battleTime"].text()>b["battleTime"].text();
    });
    struct Row{map<int64_t,int> ids;vector<string> cards;vector<Form> forms;string time;};
    vector<Row> rows;
    string selected=mode;
    for(auto& battle:battles){
        auto type=battleMode(battle);
        if(type.empty()||(selected!="auto"&&selected!=type))continue;
        auto team=battle["team"];
        if(team.size()!=1||battle["opponent"].size()!=1||fold(team.at(0)["tag"].text())!=fold(id))continue;
        auto cards=team.at(0)["cards"];
        if(cards.size()!=8)continue;
        Row row;
        for(size_t i=0;i<8;i++){
            auto c=cards.at(i);
            auto name=clean(c["name"].text());
            if(c["id"].number()<=0||name.empty())break;
            auto form=formOf(c);row.ids[form.id]=form.kind;row.forms.push_back(form);
            row.cards.push_back(std::move(name));
        }
        if(row.ids.size()!=8)continue;
        selected=type;row.time=battle["battleTime"].text();rows.push_back(row);
        if(rows.size()==10)break;
    }
    if(rows.empty())throw Miss("Нет подходящих завершённых боёв 1 на 1 с восемью картами.");
    History h;h.total=rows.size();
    h.mode=selected=="pvp"?"Кубки":selected=="classic"?"Классика":"Рейтинг";
    for(auto& r:rows){
        int n=std::count_if(rows.begin(),rows.end(),[&](auto& b){return b.ids==r.ids;});
        if(n>h.count){h.count=n;h.cards=r.cards;h.forms=r.forms;h.last=r.time;}
    }
    return h;
}
string labelFor(const string& card){
    static const map<string,string> labels={
#include "cards.inc"
    };
    auto it=labels.find(card);
    return it==labels.end()?card:it->second;
}
static string cardList(const vector<string>& cards,const vector<Form>& forms){
    string out;
    for(size_t i=0;i<cards.size();++i){
        out+=(i%4?" · ":"\n")+labelFor(cards[i]);
        int k=i<forms.size()?forms[i].kind:0;
        if(k)out+=k==1?" [ЭВО]":k==2?" [ГЕРОЙ]":" [?]";
    }
    return out;
}
string Encounter::description()const{
    string when=time;
    if(time.size()>=15&&time[8]=='T')
        when=time.substr(6,2)+"."+time.substr(4,2)+"."+time.substr(0,4)+" "+
             time.substr(9,2)+":"+time.substr(11,2)+":"+time.substr(13,2)+" UTC";
    return when+" · "+opponent.name+" "+opponent.tag+" · "+opponent.clan+" "+clanTag+
        (cards.empty()?"\nВ журнале нет восьми карт соперника.":cardList(cards,forms));
}
string History::message(const string& name)const{
    return name+" · "+mode+" · история "+to_string(count)+"/"+to_string(total)+cardList(cards,forms);
}
History Api::report(const string& player){
    return summarize(get("/players/"+url(tag(player))+"/battlelog",false),player,opts.mode);
}
}
