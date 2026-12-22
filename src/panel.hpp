#pragma once
#include "search.hpp"
namespace dl {
enum class PanelView { Standard, Demo, Live, Tentative };
Json panelPayload(const Player&,const History&,int age,PanelView);
class Panel {
    struct Server;
    std::unique_ptr<Server> server;
public:
    explicit Panel(const Options&);
    ~Panel();
    void show(const Player&,const History&,int age=-1,PanelView view=PanelView::Standard);
    void clear(bool missed=false);
};
}
