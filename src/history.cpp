#include "search.hpp"
namespace dl {
Form formOf(const Json& card){
    Form f;
    f.id=card["id"].number();
    auto level=card["evolutionLevel"];
    auto n=level.number();
    if(level.is(json_type_int))f.kind=n>=0&&n<=2?int(n):3;
    else if(!level.is(json_type_null))f.kind=3;
    auto urls=card["iconUrls"];
    if(f.kind==1)f.image=urls["evolutionMedium"].text();
    if(f.kind==2)f.image=urls["heroMedium"].text();
    if(f.image.empty())f.image=urls["medium"].text();
    return f;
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
optional<History> decodeHistory(const Json& j){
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
    return h;
}
Json encodeHistory(const History& h){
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
    j.put("count",Json::num(h.count));j.put("total",Json::num(h.total));
    return j;
}
}
