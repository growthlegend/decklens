#include "recovery.hpp"
#include "live.hpp"
#include "badge.hpp"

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
