#include "scenarios.hpp"
#include "store.hpp"
#include <sys/stat.h>
#include <unistd.h>
using namespace scenarios;

struct TempStore {
    fs::path dir;
    uint64_t space=defaultReserve+gibibyte;
    TempStore(){
        char p[]="/tmp/decklens-db-XXXXXX";
        if(!mkdtemp(p))throw Error("mkdtemp");
        dir=p;
    }
    StoreConfig config(){
        return {dir/"local"/"players.sqlite3",defaultReserve,[this](const fs::path&){return space;}};
    }
    ~TempStore(){
        std::error_code ec;
        fs::remove_all(dir,ec);
    }
};
static void storeTests(){
    TempStore tmp;
    auto config=tmp.config();
    tmp.space=defaultReserve;
    raises<LowSpace>([&]{PlayerStore store(config);},"refuse to allocate at reserve");
    check(!fs::exists(config.file),"no empty file at reserve");
    tmp.space+=gibibyte;
    auto q=nova();
    vector<SeenPlayer> batch{{"N o v a","#xyz","North Star","#ST1",144},
                             {"Nova","#ABC","Other","#ST2",150},
                             {"Pilot","#OWN","","",161}};
    {
        PlayerStore store(config);
        store.write(batch);
        auto s=store.stats();
        check(s.players==3&&s.clans==2&&s.bytes>0&&s.reserve==200*gibibyte,"store metrics");
        check(store.find("Nova").size()==2,"distinct tags share a name");
        check(store.hint(q).value().tag=="#XYZ","ignore spacing and case, require exact clan");
        Query solo;solo.name="Pilot";
        check(store.hint(solo).value().tag=="#OWN","clanless player");
        struct stat st{};
        check(stat(config.file.c_str(),&st)==0&&(st.st_mode&077)==0,"private store");
    }
    PlayerStore store(config);
    check(store.hint(q).value().clanTag=="#ST1","persistence across process lifetimes");
    store.write(vector<SeenPlayer>{{"Nova✨","#NEW","North Star","#ST1",170}});
    check(!store.hint(q),"visual namesake prevents shortcut");
    store.write(vector<SeenPlayer>{{"Nova✨","#NEW","Another","#ST3",175}});
    check(store.hint(q).value().tag=="#XYZ","clan change removes old match");
    store.write(vector<SeenPlayer>{{"Renamed","#XYZ","Other","#ST2",180,Source::Profile}});
    store.write(batch);
    check(!store.hint(q)&&store.stats().players==4,"stale roster cannot undo a rename");
    store.write(vector<SeenPlayer>{{"Nova","#XYZ","North Star","#ST1",180,Source::Battle}});
    check(!store.hint(q),"old journal entries cannot override profiles at equal time");
    auto invalid=vector<SeenPlayer>{{"OK","#TAG","Group","#ABC"},{"Bad","../bad","Group","#ABC"}};
    raises<Error>([&]{store.write(invalid);},"bad tag in batch");
    check(store.find("OK").empty(),"bad row rolls back the full batch");
    tmp.space=defaultReserve+1;
    raises<LowSpace>([&]{store.write(batch);},"reserve covers transaction overhead");
    check(store.find("Renamed").size()==1,"existing data is readable at reserve");
    {PlayerStore second(config);check(second.stats().players==4,"reopen below headroom");}
    tmp.space=defaultReserve+gibibyte;
    store.write(vector<SeenPlayer>{{"Renamed","#XYZ","North Star","#ST1",189}});
    check(store.stats().players==4,"writes resume without duplicates");
    auto link=config;
    link.file=tmp.dir/"link.db";
    fs::create_symlink(config.file,link.file);
    raises<Error>([&]{PlayerStore unsafe(link);},"store refuses symlinks");
}
int main(){
    try{
        storeTests();
        cout<<"Проверки SQLite — "<<checks<<'\n';
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}
