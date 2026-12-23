// Linked only into build/offline-live, in place of src/batch.cpp. The same
// watch loop, database, OCR and HTTP panel run without game API credentials.
#include "scenarios.hpp"

namespace dl {
static string reply(const string& path){
    using scenarios::battle,scenarios::journal;
    if(path=="/clans?name=North%20Star&limit=400")
        return R"({"items":[{"name":"North Star","tag":"#ST1"}]})";
    if(path=="/clans/%23ST1/members")
        return R"({"items":[{"name":"Nova","tag":"#XYZ"}]})";
    bool replay=path=="/players/%23OWN/battlelog";
    bool east=replay||path.starts_with("/players/%23EAST");
    if(!east&&path!="/players/%23XYZ"&&path!="/players/%23XYZ/battlelog")
        throw Error("Unexpected offline request "+path);
    auto row=replay?battle("pathOfLegend","Ranked1v1_NewArena"):
             east?battle("PvP","Ladder"):battle("trail","Showdown_Friendly");
    auto team=row["team"],player=team.at(0);
    if(east){
        player.put("tag",Json::str("#EAST"));
        player.put("name",Json::str("星夜飛龍"));
        player.put("clan",Json::parse(R"({"tag":"#SKY","name":"白虎龙"})"));
    }
    if(!path.ends_with("/battlelog"))return player.dump();
    player["cards"].at(1).put("evolutionLevel",Json::num(1));
    player["cards"].at(3).put("evolutionLevel",Json::num(2));
    if(replay){
        row.put("team",row["opponent"]);
        row.put("opponent",team);
    }
    return journal({row}).dump();
}
void gameBatch(const string& key,const vector<string>& paths,double until,
               const OnReply& accept,bool,PriorityRequest*){
    if(key!="offline"||paths.size()!=1||now()>=until)throw Error("Invalid offline request");
    cout<<"Fixture GET "<<paths.front()<<std::endl;
    accept(0,reply(paths.front()));
}
}
