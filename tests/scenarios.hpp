#pragma once
#include "live.hpp"
#include <tuple>

namespace scenarios {
using namespace dl;

inline int checks=0;
inline void check(bool result,const string& name){
    if(!result)throw Error(name);
    ++checks;
}
template<class E,class F> void raises(F fn,const string& name){
    try{fn();}
    catch(const E&){++checks;return;}
    throw Error(name);
}
inline Json battle(const string& type,const string& game,const string& when="20240101T104001.000Z"){
    auto b=Json::parse(R"({
        "deckSelection":"collection",
        "team":[{"tag":"#XYZ","name":"Nova","clan":{"name":"North Star","tag":"#ST1"},"cards":[]}],
        "opponent":[{"tag":"#OWN","name":"Pilot"}],
        "gameMode":{}
    })");
    b.put("type",Json::str(type));
    b.put("battleTime",Json::str(when));
    b["gameMode"].put("name",Json::str(game));
    for(int i=1;i<=8;++i){
        auto card=Json::object();
        card.put("id",Json::num(i));
        card.put("name",Json::str("Card "+to_string(i)));
        b["team"].at(0)["cards"].push(card);
    }
    return b;
}
inline Json journal(std::initializer_list<Json> rows){
    auto log=Json::array();
    for(auto& row:rows)log.push(row);
    return log;
}
inline Query nova(){
    Query q;
    q.name="Nova";q.clan="North Star";q.names={"Nova","Nova","Nova"};
    return q;
}
}
