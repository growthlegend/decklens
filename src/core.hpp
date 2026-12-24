#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <json-c/json.h>

namespace dl {
inline constexpr char version[]="5.6-dev";
using std::string, std::vector, std::pair, std::map, std::set, std::optional;
using std::cout, std::cerr, std::to_string, std::min, std::max;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Error = std::runtime_error;
struct BadQuery : Error {using Error::Error;};
struct NotFound : Error {using Error::Error;};
struct Miss : Error {using Error::Error;};
struct Ambiguous : Miss {using Miss::Miss;};
struct NeedName : Miss {using Miss::Miss;};
extern std::atomic<bool> stop;
double now();
string clean(const string&), fold(const string&), visual(const string&), letters(const string&);
string clanKey(const string&);
string nickKey(const string&);
string utf8(const std::u32string&), tag(string), url(const string&), hexpoints(const string&);
std::u32string chars(const string&);
vector<string> spellings(const string&);
string join(const vector<string>&, const string&);
string timer(int);
fs::path home();

class Json {
    json_object* p;
    explicit Json(json_object* v): p(v) {}
public:
    Json(): p(nullptr) {}
    static Json parse(const string&);
    static Json object(){return Json(json_object_new_object());}
    static Json array(){return Json(json_object_new_array());}
    static Json str(const string& s){return Json(json_object_new_string(s.c_str()));}
    static Json num(int64_t i){return Json(json_object_new_int64(i));}
    Json(const Json& o):p(json_object_get(o.p)){}
    Json(Json&& o) noexcept:p(std::exchange(o.p,nullptr)){}
    Json& operator=(Json v){std::swap(p,v.p);return *this;}
    ~Json(){if(p)json_object_put(p);}
    bool is(json_type t)const{return p?json_object_get_type(p)==t:t==json_type_null;}
    string text()const{
        if(!is(json_type_string))return {};
        string value(json_object_get_string(p),json_object_get_string_len(p));
        if(value.find('\0')!=value.npos)throw Error("Нулевой байт в текстовом поле JSON.");
        return value;
    }
    int64_t number()const{return is(json_type_int)?json_object_get_int64(p):0;}
    bool yes()const{return p && json_object_get_boolean(p);}
    string dump()const{return p?json_object_to_json_string_ext(p,JSON_C_TO_STRING_PLAIN):"null";}
    size_t size()const{return is(json_type_array)?json_object_array_length(p):0;}
    Json at(size_t n)const{return n<size()?Json(json_object_get(json_object_array_get_idx(p,n))):Json();}
    Json operator[](const char* k)const{
        return is(json_type_object)?Json(json_object_get(json_object_object_get(p,k))):Json();
    }
    void put(const char* k,const Json& v){json_object_object_add(p,k,json_object_get(v.p));}
    void push(const Json& v){json_object_array_add(p,json_object_get(v.p));}
};
void save(const fs::path&, const Json&);
Json load(const fs::path&,bool secret=false,int64_t limit=1024*1024);
struct Settings {
    string key,bot;
    int64_t chat=0;
    static Settings read(bool optional=false);
    void write()const;
    void notify(const string&)const;
};
void setup();
void init_network();
string get_game(const string& key,const string& path,double until=0);
inline constexpr size_t rosterWidth=3;
inline constexpr double rosterSpacing=.090;
// Set by the first exact roster hit. All callbacks execute on the search thread.
struct PriorityRequest {
    string path;
    double deadline=0;
    bool allowPartial=false;
    std::function<void(const string&)> ready;
};
using OnReply=std::function<bool(size_t,const string&)>;
using BatchFetch=std::function<void(const vector<string>&,double,const OnReply&,PriorityRequest&)>;
void gameBatch(const string&,const vector<string>&,double,const OnReply&,bool trace,PriorityRequest* urgent=nullptr);
struct Box {int x=0,y=0,w=0,h=0;};
using Layout = std::array<Box,3>;
inline constexpr int reserveGiB=200;
struct Options {
    string dbFile;
    bool db=false,countries=false;
    int reserve=reserveGiB,requests=25;
    string nickLang,clanLang;
    string cmd,ip="auto",me,clanTag,mode="auto",lang="auto",video,dump;
    bool live=false,tentative=false;
    int budget=10000;
    bool noClan=false,noNickModel=false;
    bool pip=false,manualSender=false,fast=false,refresh=false,noExamples=false,preview=false,debug=false,trace=false,x11=false,airplay=false,rtmp=false;
    int pipPort=8765,port=1935,runs=0;
    vector<string> args;
};
struct Reading {
    string name,clan;
    int seconds=-1;
    bool replay=false;
    int nc=0,cc=0;
    string nickModel{},clanModel{};
    bool nameOnly=false;
    string nickAlternative{};
};
}
