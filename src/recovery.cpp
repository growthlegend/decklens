#include "recovery.hpp"
#include "live.hpp"
#include "badge.hpp"
#include <glib.h>

namespace dl {
namespace {
// An isolated dot between two pairs of letters can be a missing stem.
// Keep it literal everywhere else, including manual queries and exact keys.
bool compatibleClan(const string& observed,const string& candidate){
    auto a=chars(clanKey(observed)),b=chars(clanKey(candidate));
    if(a==b)return true;
    if(a.size()<5||a.size()!=b.size())return false;
    auto i=a.find_first_of(U"•·");
    if(i==a.npos||i<2||i+2>=a.size())return false;
    a[i]=b[i];
    auto label=utf8(b);
    return a==b&&letters(label)==label;
}

// Count only missing Latin accents. Preserve the underlying letters, all
// punctuation and every accent that was actually observed.
int lostAccents(const string& observed,const string& candidate){
    auto a=chars(clanKey(observed)),b=chars(clanKey(candidate));
    if(a==b)return 0;
    if(a.size()<6||a.size()!=b.size())return -1;
    int lost=0;
    for(size_t i=0;i<a.size();++i)if(a[i]!=b[i]){
        gunichar base=0,mark=0;
        if(!g_unichar_decompose(b[i],&base,&mark)||base!=a[i]||base<'a'||base>'z'||
           mark<0x300||mark>0x36f)return -1;
        ++lost;
    }
    return lost;
}

bool confusedDigit(const string& observed,const string& candidate){
    auto a=chars(nickKey(observed)),b=chars(nickKey(candidate));
    if(a==b||a.size()!=b.size())return false;
    size_t suffix=b.find_last_not_of(U"0123456789");
    if(suffix==b.npos||suffix<3||suffix+3>b.size())return false;
    size_t i=std::mismatch(a.begin(),a.end(),b.begin()).first-a.begin();
    if(i<=suffix||!(((a[i]=='i'||a[i]=='l')&&b[i]=='1')||(a[i]=='o'&&b[i]=='0')))return false;
    a[i]=b[i];
    return a==b;
}
}

optional<SeenPlayer> spellingHint(const Query& q,const vector<SeenPlayer>& players,bool hasBadge){
    auto nick=nickKey(q.name);
    auto same=[&](const string& name){return nickKey(name)==nick;};
    if(q.manual||!q.pairs.empty()||chars(visual(nick)).size()<6)return {};
    if(!q.confirmedPair&&(q.names.size()<2||
       std::count_if(q.names.begin(),q.names.end(),same)*2<=int(q.names.size())))return {};
    if(!hasBadge&&(!q.confirmedPair||chars(letters(nick)).size()<8||chars(letters(q.clan)).size()<10))return {};
    optional<SeenPlayer> match;
    for(auto& p:players){
        auto lost=lostAccents(q.clan,p.clan);
        if(lost<0||lost>2)continue;
        // The index includes decorated namesakes. Any such collision vetoes the hint.
        if(match||p.clanTag.empty())return {};
        if(same(p.name)){
            if(!lost)return {};
        }else if(!hasBadge||lost>1||!confusedDigit(q.name,p.name))return {};
        for(auto& label:q.alternatives){
            int other=lostAccents(label,p.clan);
            if(other<0||other>lost)return {};
        }
        match=p;
    }
    return match;
}

optional<Query> Tracker::repeated(int badge)const{
    if(badge<=0||rows.size()<3)return {};
    const auto& [stamp,last]=rows.back();
    auto clan=clanKey(last.clan);
    if(chars(clan).size()<3||last.cc<80)return {};
    map<string,int> votes;
    for(auto it=rows.rbegin();it!=rows.rend();++it){
        const auto& [when,r]=*it;
        if(stamp-when>2.5||clanKey(r.clan)!=clan)break;
        if(r.nc<75||r.cc<80)continue;
        // Reuse the script mapping for equal-looking letters, without visual()'s
        // removal of punctuation or its digit substitutions.
        auto name=clanKey(r.name);
        if(chars(letters(name)).size()>=3)++votes[name];
        if(!r.nickAlternative.empty()){
            auto other=clanKey(r.nickAlternative);
            if(other!=name&&chars(letters(other)).size()>=3)++votes[other];
        }
    }
    Query q;
    q.clan=last.clan;q.replay=last.replay;q.requiredBadge=badge;
    for(auto& [name,count]:votes)if(count>=2)q.names.push_back(name);
    if(q.names.empty()||q.names.size()>4)return {};
    return q;
}

optional<Query> LiveAttempts::select(optional<Query> regular,const Tracker& tracker,
                                     const BadgeVotes& votes,const Reading& r,const Options& o){
    if(regular&&admit(*regular))return regular;
    if(!o.tentative||!o.clanTag.empty()||(!o.db&&(!r.replay||o.me.empty()))||
       r.nameOnly||checkedEvidence.size()>=8)return {};
    auto q=tracker.repeated(votes.confirmed(r.clan));
    if(!q)return {};
    auto key=q->names;
    key.push_back(clanKey(q->clan));
    key.push_back(to_string(q->requiredBadge));
    if(!checkedEvidence.insert(std::move(key)).second)return {};
    return q;
}

optional<SeenPlayer> matchEvidence(const Query& q,const vector<SeenPlayer>& players){
    if(q.manual||q.requiredBadge<=0||q.names.empty()||q.names.size()>4||q.clan.empty())return {};
    optional<SeenPlayer> match;
    set<string> appearances;
    for(auto& name:q.names)appearances.insert(visual(name));
    for(auto& p:players){
        if(!compatibleClan(q.clan,p.clan)||!appearances.contains(visual(p.name)))continue;
        // Even a decorated namesake, or a real clan with the literal dot, can
        // invalidate the shortcut. Never break ties using the badge alone.
        if(p.clanTag.empty()||std::find(q.names.begin(),q.names.end(),clanKey(p.name))==q.names.end()||
           (match&&(match->tag!=p.tag||match->clanTag!=p.clanTag||nickKey(match->name)!=nickKey(p.name))))
            throw NeedName("Варианты OCR не определяют одну пару ника и клана.");
        match=p;
    }
    return match;
}
}
