#include "store.hpp"
#include <iomanip>
#include <unistd.h>
using namespace dl;

int main(int argc,char** argv){
    char path[]="/tmp/decklens-bench-XXXXXX";
    if(!mkdtemp(path))return 1;
    struct Cleanup {
        fs::path dir;
        ~Cleanup(){std::error_code ec;fs::remove_all(dir,ec);}
    } cleanup{path};
    try{
        size_t count=argc==2?std::stoul(argv[1]):100000;
        if(!count||count>1000000)throw Error("Допустимо от 1 до 1000000 записей.");
        // The small synthetic database lives in a temporary directory only.
        StoreConfig cfg{fs::path(path)/"bench.db",gibibyte};
        auto start=now();
        {
            PlayerStore db(cfg);
            vector<SeenPlayer> rows;
            for(size_t i=0;i<count;++i){
                auto suffix=to_string(1000000+i);
                rows.push_back({"Player "+suffix,"#P"+suffix,"North Star","#C"+to_string(1000+i/50)});
                if(rows.size()==PlayerStore::batchSize||i+1==count){
                    db.write(rows);rows.clear();
                }
            }
        }
        auto duration=now()-start;
        PlayerStore db(cfg);
        auto stats=db.stats();
        if(stats.players!=int64_t(count))throw Error("Потеряны записи.");
        Query q;q.clan="North Star";
        vector<double> samples;
        for(size_t i=1;i<=2000;++i){
            auto suffix=to_string(1000000+(i*104729)%count);
            q.name="Player "+suffix;
            auto t=now();
            auto hit=db.hint(q);
            samples.push_back(1e6*(now()-t));
            if(!hit||hit->tag!="#P"+suffix)throw Error("Не найден "+q.name);
        }
        std::sort(samples.begin(),samples.end());
        cout<<std::fixed<<std::setprecision(1)<<"SQLite · строк "<<stats.players<<" · кланов "<<stats.clans
            <<" · байт "<<stats.bytes<<" · запись "<<duration<<" с\n"
            <<"2 000 запросов после открытия базы · медиана "<<samples[1000]
            <<" мкс · p95 "<<samples[1899]<<" мкс (без OCR и сети)\n";
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}
