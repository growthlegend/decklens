#include "index.hpp"
#include <iomanip>
using namespace dl;

// The benchmark covers a lookup in a prepared index only. It never uses the network.
int main(){
    Snapshot s;
    s.key=clanKey("JAPAN");s.clanCount=300;
    for(int k=0;k<14998;++k)
        s.players.push_back({"Other"+to_string(k),"#X"+to_string(10000+k),"JAPAN"});
    s.players.push_back({"Lynx Moon","#ABC","JAPAN"});
    s.players.push_back({"AIRON","#YYY","JAPAN"});
    auto start=now();s.build();
    cout<<std::fixed<<std::setprecision(2)<<"Построение индекса на 15 000 вымышленных игроков — "
        <<(now()-start)*1000<<" мс.\n";
    for(bool fuzzy:{false,true}){
        Query q;q.clan="JAPAN";
        if(fuzzy)q.names={"LyNnx moon","LyNnnx mvoon","lynNx mooon"};
        else q.name="AIRON";
        vector<double> samples;
        int n=fuzzy?1:10000;
        for(int pass=0;pass<11;++pass){
            auto t=now();
            for(int i=0;i<n;++i){
                auto p=choose(s.players,q,&s);
                if(!p||p->tag!=(fuzzy?"#ABC":"#YYY"))return 1;
            }
            samples.push_back(1e6*(now()-t)/n);
        }
        std::sort(samples.begin(),samples.end());
        cout<<(fuzzy?"Поиск по трём вариантам ника":"Точный поиск")
            <<" · медиана — "<<samples[5]<<" мкс.\n";
    }
    cout<<"Время OCR, сети, загрузки с диска и передачи видео сюда не входит.\n";
}
