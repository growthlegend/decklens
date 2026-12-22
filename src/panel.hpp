#pragma once
#include "search.hpp"
namespace dl {
class Panel {
    struct Server;
    std::unique_ptr<Server> server;
public:
    explicit Panel(const Options&);
    ~Panel();
    void show(const Player&,const History&,int age=-1,bool demo=false,bool tentative=false);
    void clear(bool missed=false);
};
}
