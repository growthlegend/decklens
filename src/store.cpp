#include "store.hpp"
#include <sqlite3.h>
#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace dl {
fs::path databasePath(){
    if(auto dir=std::getenv("XDG_DATA_HOME");dir&&*dir)return fs::path(dir)/"decklens"/"players.sqlite3";
    if(auto dir=std::getenv("HOME");dir&&*dir)return fs::path(dir)/".local/share/decklens/players.sqlite3";
    throw Error("Не задан HOME или XDG_DATA_HOME.");
}
namespace {
constexpr int schema=1;
constexpr int appId=0x444c4e53; // DLNS
// Bounded batches, rollback journal and conservative headroom on the DB volume.
// Do not use a WAL that could grow independently of the database size.
constexpr uint64_t headroom=64ULL<<20;
constexpr uint64_t maxGrowth=8ULL<<20;
using Connection=std::unique_ptr<sqlite3,decltype(&sqlite3_close_v2)>;
using Prepared=std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)>;

void require(sqlite3* db,int rc){
    if(rc==SQLITE_OK)return;
    if(rc==SQLITE_FULL)throw LowSpace("SQLite достигла лимита записи.");
    throw Error("SQLite — "+string(db?sqlite3_errmsg(db):sqlite3_errstr(rc)));
}
void execute(sqlite3* db,const string& sql){
    require(db,sqlite3_exec(db,sql.c_str(),nullptr,nullptr,nullptr));
}
class Statement {
    sqlite3* db;
    Prepared stmt{nullptr,sqlite3_finalize};
public:
    Statement(sqlite3* db,const string& sql):db(db){
        sqlite3_stmt* s=nullptr;
        int code=sqlite3_prepare_v2(db,sql.c_str(),-1,&s,nullptr);
        stmt.reset(s);
        require(db,code);
    }
    void bind(int i,const string& s){
        require(db,sqlite3_bind_text(stmt.get(),i,s.data(),int(s.size()),SQLITE_TRANSIENT));
    }
    void bind(int i,int64_t n){require(db,sqlite3_bind_int64(stmt.get(),i,n));}
    bool next(){
        int rc=sqlite3_step(stmt.get());
        if(rc==SQLITE_ROW)return true;
        if(rc!=SQLITE_DONE)require(db,rc);
        return false;
    }
    void run(){
        if(next())throw Error("SQLite — неожиданный ответ на запись.");
        require(db,sqlite3_reset(stmt.get()));
    }
    string text(int i)const{
        auto value=sqlite3_column_text(stmt.get(),i);
        return value?reinterpret_cast<const char*>(value):"";
    }
    int64_t number(int i)const{return sqlite3_column_int64(stmt.get(),i);}
};
int64_t number(sqlite3* db,const string& query){
    Statement stmt(db,query);
    if(!stmt.next())throw Error("SQLite — нет значения.");
    return stmt.number(0);
}
string appearance(const string& s){
    auto v=visual(s);
    return v.empty()?nickKey(s):v;
}
}

struct PlayerStore::Impl {
    StoreConfig config;
    Connection conn{nullptr,sqlite3_close_v2};
    sqlite3* handle()const{return conn.get();}
    uint64_t available()const{
        auto dir=config.file.parent_path();
        while(!fs::exists(dir)){
            if(dir==dir.parent_path())throw Error("Нет раздела для базы.");
            dir=dir.parent_path();
        }
        auto n=config.available?config.available(dir):fs::space(dir).available;
        if(n==uint64_t(-1))throw Error("Не удалось определить свободное место для базы.");
        return n;
    }
    void checkSpace()const{
        auto bytes=available();
        if(bytes<config.reserve||bytes-config.reserve<headroom)
            throw LowSpace("Запись в базу приостановлена. Резерв свободного места — "+
                           to_string(config.reserve/gibibyte)+" ГиБ плюс 64 МиБ для транзакции.");
    }
    template<class F> void transaction(F action){
        auto db=handle();
        execute(db,"BEGIN IMMEDIATE");
        try{
            checkSpace();
            auto pages=number(db,"PRAGMA page_count"),size=number(db,"PRAGMA page_size");
            execute(db,"PRAGMA max_page_count="+to_string(pages+maxGrowth/size));
            action();
            // The journal is still present. Recheck before making changes durable.
            if(available()<config.reserve+maxGrowth)throw LowSpace("Место на диске закончилось во время записи.");
            execute(db,"COMMIT");
        }catch(...){
            sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);
            throw;
        }
    }
    explicit Impl(StoreConfig cfg):config(std::move(cfg)){
        auto& file=config.file;
        if(file.empty())file=databasePath();
        file=fs::absolute(file);
        struct stat st{};
        if(lstat(file.c_str(),&st)!=0){
            if(errno!=ENOENT)throw Error("Не удалось проверить файл базы "+file.string());
            checkSpace();
            auto dir=file.parent_path();
            if(fs::create_directories(dir)&&chmod(dir.c_str(),0700)!=0)
                throw Error("Не удалось защитить каталог базы.");
            int fd=open(file.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
            if(fd>=0)close(fd);
            else if(errno!=EEXIST)throw Error("Не удалось создать базу "+file.string());
        }
        if(lstat(file.c_str(),&st)||!S_ISREG(st.st_mode)||st.st_uid!=getuid()||(st.st_mode&077))
            throw Error("База должна быть личным файлом с правами 600 — "+file.string());
        sqlite3* db=nullptr;
        int rc=sqlite3_open_v2(file.c_str(),&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_NOFOLLOW,nullptr);
        conn.reset(db);
        require(db,rc);
        require(db,sqlite3_busy_timeout(db,100));
        execute(db,"PRAGMA trusted_schema=OFF; PRAGMA temp_store=MEMORY; PRAGMA cache_size=-8192;");
        if(number(db,"PRAGMA application_id")==0&&number(db,"PRAGMA user_version")==0&&
           number(db,"SELECT count(*) FROM sqlite_schema")==0){
            transaction([&]{
                execute(db,R"(
                    CREATE TABLE IF NOT EXISTS players(
                        tag TEXT PRIMARY KEY NOT NULL,
                        name TEXT NOT NULL, appearance TEXT NOT NULL,
                        clan TEXT NOT NULL, clan_key TEXT NOT NULL, clan_tag TEXT NOT NULL,
                        seen INTEGER NOT NULL, source INTEGER NOT NULL,
                        last_log INTEGER NOT NULL DEFAULT 0
                    );
                    CREATE INDEX IF NOT EXISTS by_name ON players(appearance,clan_key,seen DESC);
                    CREATE INDEX IF NOT EXISTS next_log ON players(last_log);
                    CREATE TABLE IF NOT EXISTS clans(
                        tag TEXT PRIMARY KEY NOT NULL,
                        name TEXT NOT NULL, seen INTEGER NOT NULL,
                        last_roster INTEGER NOT NULL DEFAULT 0
                    );
                    CREATE INDEX IF NOT EXISTS next_roster ON clans(last_roster);
                )");
                execute(db,"PRAGMA application_id="+to_string(appId)+"; PRAGMA user_version="+to_string(schema));
            });
        }
        if(number(db,"PRAGMA application_id")!=appId||number(db,"PRAGMA user_version")!=schema)
            throw Error("Формат файла не поддерживается. Нужна база DeckLens.");
        execute(db,"PRAGMA journal_mode=DELETE; PRAGMA synchronous=FULL;");
    }
};

PlayerStore::PlayerStore(StoreConfig config):db(std::make_unique<Impl>(std::move(config))){}
PlayerStore::~PlayerStore()=default;
void PlayerStore::checkSpace()const{db->checkSpace();}
StoreStats PlayerStore::stats()const{
    auto s=db->handle();
    return {number(s,"SELECT count(*) FROM players"),number(s,"SELECT count(*) FROM clans"),
            fs::file_size(db->config.file),db->available(),db->config.reserve};
}
bool PlayerStore::empty()const{
    return number(db->handle(),"SELECT NOT EXISTS(SELECT 1 FROM players)")!=0;
}
optional<string> PlayerStore::due(Refresh kind,int64_t before)const{
    Statement query(db->handle(),kind==Refresh::Clan?
        "SELECT tag FROM clans WHERE last_roster<? ORDER BY last_roster,rowid LIMIT 1":
        "SELECT tag FROM players WHERE last_log<? ORDER BY last_log,rowid LIMIT 1");
    query.bind(1,before);
    if(!query.next())return {};
    return tag(query.text(0));
}
void PlayerStore::refreshed(Refresh kind,const string& id,int64_t stamp){
    db->transaction([&]{
        Statement update(db->handle(),kind==Refresh::Clan?
            "UPDATE clans SET last_roster=? WHERE tag=?":"UPDATE players SET last_log=? WHERE tag=?");
        update.bind(1,stamp);update.bind(2,tag(id));update.run();
    });
}
bool PlayerStore::countriesStale(int64_t before)const{
    auto s=db->handle();
    if(!number(s,"SELECT EXISTS(SELECT 1 FROM sqlite_schema WHERE type='table' AND name='country_boards')"))
        return true;
    return number(s,"SELECT coalesce(max(listed),0) FROM country_boards")<before;
}
void PlayerStore::listCountries(const set<int64_t>& countries,int64_t stamp){
    if(countries.empty()||countries.size()>500||*countries.begin()<=0||*countries.rbegin()>INT32_MAX||stamp<=0)
        throw Error("Неверный список стран.");
    db->transaction([&]{
        auto s=db->handle();
        execute(s,R"(CREATE TABLE IF NOT EXISTS country_boards(
            id INTEGER PRIMARY KEY, listed INTEGER NOT NULL, refreshed INTEGER NOT NULL DEFAULT 0
        ))");
        Statement add(s,R"(INSERT INTO country_boards(id,listed) VALUES(?,?)
            ON CONFLICT(id) DO UPDATE SET listed=excluded.listed)");
        for(auto id:countries){
            add.bind(1,id);add.bind(2,stamp);add.run();
        }
        Statement remove(s,"DELETE FROM country_boards WHERE listed<?");
        remove.bind(1,stamp);remove.run();
    });
}
optional<int64_t> PlayerStore::dueCountry(int64_t before)const{
    Statement query(db->handle(),"SELECT id FROM country_boards WHERE refreshed<? ORDER BY refreshed,id LIMIT 1");
    query.bind(1,before);
    if(!query.next())return {};
    return query.number(0);
}
void PlayerStore::refreshedCountry(int64_t country,int64_t stamp){
    db->transaction([&]{
        Statement update(db->handle(),"UPDATE country_boards SET refreshed=? WHERE id=?");
        update.bind(1,stamp);update.bind(2,country);update.run();
    });
}
void PlayerStore::write(std::span<const SeenPlayer> rows){
    if(rows.empty())return;
    if(rows.size()>batchSize)throw Error("Слишком большая транзакция игроков.");
    auto s=db->handle();
    db->transaction([&]{
        // The API rejects text searches shorter than three characters.
        // Build this sparse index on the first write, including for older DBs.
        execute(s,R"(CREATE INDEX IF NOT EXISTS short_clans ON clans(name COLLATE NOCASE,seen DESC)
                      WHERE length(name)<3)");
        Statement player(s,R"(
            INSERT INTO players(tag,name,appearance,clan,clan_key,clan_tag,seen,source)
            VALUES(?,?,?,?,?,?,?,?)
            ON CONFLICT(tag) DO UPDATE SET
                name=excluded.name,appearance=excluded.appearance,clan=excluded.clan,
                clan_key=excluded.clan_key,clan_tag=excluded.clan_tag,
                seen=excluded.seen,source=excluded.source
            WHERE (excluded.seen,excluded.source)>=(players.seen,players.source)
        )");
        Statement group(s,R"(
            INSERT INTO clans(tag,name,seen) VALUES(?,?,?)
            ON CONFLICT(tag) DO UPDATE SET name=excluded.name,seen=excluded.seen
            WHERE excluded.seen>=clans.seen
        )");
        auto stamp=std::time(nullptr);
        for(auto& row:rows){
            auto name=clean(row.name),clan=clean(row.clan);
            auto clanId=row.clanTag.empty()?string{}:tag(row.clanTag);
            auto seen=row.seen?row.seen:stamp;
            if(name.empty()||name.size()>400||clan.size()>400||(!clanId.empty()&&clan.empty())||
               seen<1||seen>stamp+300)throw Error("Недопустимая запись игрока.");
            player.bind(1,tag(row.tag));player.bind(2,name);player.bind(3,appearance(name));
            player.bind(4,clan);player.bind(5,clanKey(clan));player.bind(6,clanId);
            player.bind(7,seen);player.bind(8,int(row.source));player.run();
            if(!clanId.empty()){
                group.bind(1,clanId);group.bind(2,clan);group.bind(3,seen);group.run();
            }
        }
    });
}
vector<SeenPlayer> PlayerStore::find(const string& name,const optional<string>& clan,int limit)const{
    if(limit<1||limit>100||clean(name).empty())throw Error("Проверь имя и предел выборки из базы.");
    string sql="SELECT name,tag,clan,clan_tag,seen,source FROM players WHERE appearance=?1";
    if(clan)sql+=" AND clan_key=?2";
    // The global lookup may contain millions of common names. Use index order.
    sql+=" ORDER BY clan_key,seen DESC LIMIT ?3";
    Statement query(db->handle(),sql);
    query.bind(1,appearance(name));
    if(clan)query.bind(2,clanKey(*clan));
    query.bind(3,limit);
    vector<SeenPlayer> result;
    while(query.next())
        result.push_back({query.text(0),tag(query.text(1)),query.text(2),query.text(3),
                          query.number(4),Source(query.number(5))});
    return result;
}
optional<SeenPlayer> PlayerStore::hint(const Query& q)const{
    if(q.name.empty()||!q.pairs.empty())return {};
    const auto key=clanKey(q.clan);
    for(auto& label:q.alternatives)if(clanKey(label)!=key)return {};
    auto hits=find(q.name,q.clan,2);
    if(hits.size()!=1||nickKey(hits[0].name)!=nickKey(q.name))return {};
    return hits.front();
}
vector<Clan> PlayerStore::shortClans(const string& label)const{
    auto name=clean(label);
    if(name.empty()||chars(name).size()>=3)return {};
    auto s=db->handle();
    if(!number(s,"SELECT EXISTS(SELECT 1 FROM sqlite_schema WHERE type='index' AND name='short_clans')"))
        return {};
    Statement rows(s,R"(SELECT name,tag FROM clans
        WHERE length(name)<3 AND name=? COLLATE NOCASE ORDER BY seen DESC LIMIT 6)");
    rows.bind(1,name);
    vector<Clan> matches;
    while(rows.next())matches.push_back({rows.text(0),tag(rows.text(1))});
    return matches;
}
void PlayerStore::cacheDeck(const string& id,const string& filter,const History& h,int64_t fetched){
    if(!validMode(filter)||fetched<=0)throw Error("Проверь параметры кэша колоды.");
    auto encoded=encodeHistory(h).dump();
    if(encoded.size()>65536)throw Error("Слишком большая запись статистики колоды.");
    auto s=db->handle();
    db->transaction([&]{
        // Optional table. Existing player-only databases remain usable, even
        // with no free space to create a cache.
        execute(s,R"(
            CREATE TABLE IF NOT EXISTS decks(
                tag TEXT NOT NULL, filter TEXT NOT NULL, fetched INTEGER NOT NULL,
                summary TEXT NOT NULL, PRIMARY KEY(tag,filter)
            );
            CREATE INDEX IF NOT EXISTS deck_expiry ON decks(fetched);
        )");
        Statement prune(s,R"(
            DELETE FROM decks WHERE rowid IN
            (SELECT rowid FROM decks WHERE fetched<=? ORDER BY fetched LIMIT 8)
        )");
        prune.bind(1,fetched-deckTTL);prune.run();
        Statement upsert(s,R"(
            INSERT INTO decks(tag,filter,fetched,summary) VALUES(?,?,?,?)
            ON CONFLICT(tag,filter) DO UPDATE SET fetched=excluded.fetched,summary=excluded.summary
            WHERE excluded.fetched>=decks.fetched
        )");
        upsert.bind(1,tag(id));upsert.bind(2,filter);upsert.bind(3,fetched);upsert.bind(4,encoded);
        upsert.run();
    });
}
optional<CachedDeck> PlayerStore::deck(const string& id,const string& filter,int64_t current)const{
    auto s=db->handle();
    if(!validMode(filter)||!number(s,"SELECT EXISTS(SELECT 1 FROM sqlite_schema WHERE type='table' AND name='decks')"))
        return {};
    Statement query(s,"SELECT fetched,summary FROM decks WHERE tag=? AND filter=? AND length(summary)<=65536");
    query.bind(1,tag(id));query.bind(2,filter);
    if(!query.next())return {};
    auto fetched=query.number(0);
    if(fetched<=0||current<fetched||current-fetched>=deckTTL)return {};
    auto h=decodeHistory(Json::parse(query.text(1)));
    if(!h)return {};
    return CachedDeck{std::move(*h),int(current-fetched)};
}
}
