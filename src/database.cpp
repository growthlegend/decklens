#include "store.hpp"
#include "sync.hpp"

namespace dl {
StoreConfig storeConfig(const Options& o){
    return {o.dbFile.empty()?databasePath():fs::path(o.dbFile),uint64_t(o.reserve)*gibibyte};
}
SeenPlayer readPlayer(const Json& row,Source source,int64_t stamp){
    auto name=clean(row["name"].text());
    auto group=row["clan"];
    auto clan=clean(group["name"].text());
    auto clanTag=group["tag"].text();
    if(name.empty()||name.size()>400||clan.size()>400||
       (!group.is(json_type_null)&&!group.is(json_type_object))||(!clanTag.empty()&&clan.empty()))
        throw Error("Нет корректного ника или клана.");
    return {name,tag(row["tag"].text()),clan,clanTag.empty()?"":tag(clanTag),stamp,source};
}
namespace {
void importFile(PlayerStore& db,const string& file){
    std::ifstream in(file);
    if(!in)throw Error("Не удалось открыть "+file);
    std::array<char,65536> line{};
    vector<SeenPlayer> rows;
    rows.reserve(PlayerStore::batchSize);
    size_t number=0,committed=0;
    auto saveBatch=[&]{
        db.write(rows);
        committed+=rows.size();
        rows.clear();
    };
    try{
        while(!stop&&in.getline(line.data(),line.size())){
            ++number;
            // getline counts a consumed newline, except on the final unterminated line.
            auto bytes=size_t(in.gcount())-(in.eof()?0:1);
            if(!bytes)continue;
            auto row=Json::parse(string(line.data(),bytes));
            auto when=row["seenAt"];
            if(!when.is(json_type_null)&&(!when.is(json_type_int)||when.number()<=0))
                throw Error("Поле seenAt должно содержать время Unix в секундах.");
            // An undated import is only a hint and must not overwrite live observations.
            rows.push_back(readPlayer(row,Source::Import,when.is(json_type_null)?1:when.number()));
            if(rows.size()==PlayerStore::batchSize)saveBatch();
        }
        if(!stop){
            if(in.bad()||!in.eof())throw Error("Ошибка чтения или строка длиннее 65535 байт.");
            saveBatch();
        }
    }catch(const Error& e){
        throw Error(string(e.what())+" Импорт остановлен около строки "+to_string(number)+
                    ". Уже записано строк — "+to_string(committed)+".");
    }
    cout<<"Обработано строк — "<<committed<<". Игроков в базе — "<<db.stats().players<<'\n';
}
}
void databaseCommand(const Options& o){
    auto config=storeConfig(o);
    const auto& action=o.args.at(0);
    if(action=="status"){
        cout<<"База — "<<config.file.string()<<"\nРезерв свободного места — "<<o.reserve<<" ГиБ.\n";
        if(!fs::exists(config.file)){
            cout<<"База ещё не создана. Игроков — 0. Кланов — 0.\n";
            return;
        }
    }else if(action=="find"&&!fs::exists(config.file))
        throw Miss("База ещё не создана.");
    PlayerStore db(config);
    if(action=="status"){
        auto s=db.stats();
        cout<<"Игроков — "<<s.players<<" · Кланов — "<<s.clans
            <<"\nРазмер — "<<s.bytes<<" байт · свободно "<<s.free/gibibyte<<" ГиБ.\n";
        try{db.checkSpace();}catch(const LowSpace& e){cout<<e.what()<<'\n';}
    }else if(action=="sync"){
        db.checkSpace();
        init_network();
        auto settings=Settings::read();
        auto report=syncPlayers(db,o,[&](const string& path){
            return get_game(settings.key,path,now()+8);
        },[]{
            // At most two requests per second, including retries and seeds.
            for(int i=0;i<10&&!stop;++i)std::this_thread::sleep_for(std::chrono::milliseconds(50));
        });
        auto s=db.stats();
        cout<<"Запросов — "<<report.requests<<" · пропущено — "<<report.skipped
            <<" · обработано строк — "<<report.observations<<"\nИгроков — "<<s.players<<" · кланов — "<<s.clans<<'\n';
        if(!s.players)cout<<"Попробуй db sync --me '#СВОЙТЕГ' или --clan-tag '#ТЕГКЛАНА'.\n";
    }else if(action=="import"){
        importFile(db,o.args.at(1));
    }else if(action=="find"){
        optional<string> clan;
        if(o.noClan)clan="";
        else if(o.args.size()==3)clan=clean(o.args[2]);
        auto rows=db.find(o.args[1],clan);
        if(rows.empty())throw Miss("Нет такого имени в локальной базе.");
        cout<<"Локальные кандидаты, до 20 визуально близких имён. Профили не проверялись.\n";
        for(auto& row:rows)
            cout<<row.tag<<"  "<<row.name<<" · "<<(row.clan.empty()?"без клана":row.clan)
                <<" "<<row.clanTag<<'\n';
    }
}
}
