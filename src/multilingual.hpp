#pragma once
#include "core.hpp"
namespace dl {
struct Crop {int w=0,h=0;vector<uint8_t> v;bool gap=false;};
struct Hit {
    string first;
    int second=0;
    string source;
};
const vector<pair<string,string>>& gameLanguages();
void listLanguages();
vector<string> languageGroups(const set<string>& available,const string& mode);
class Model;
class NicknameNet;
class Recognizer {
    vector<string> groups;
    map<string,std::unique_ptr<Model>> loaded;
    bool automatic=false,digits=false;
    string preferred,last;
    int remaining=0;
    Hit run(const string&,const Crop&);
    Hit readTessName(const Crop&,int,bool);
    std::unique_ptr<Model> precise;
    std::unique_ptr<NicknameNet> specialist;
    string preciseGroup;
public:
    explicit Recognizer(bool timer);
    Recognizer(const set<string>& available,const string& mode);
    ~Recognizer();
    set<string> available();
    Hit read(const Crop&,int pass,bool quick=false);
    string description()const;
    void enableNicknameModel(const fs::path& directory);
    void enableNicknameNet(const fs::path& file);
    Hit readName(const Crop&,int pass,bool quick);
};
}
