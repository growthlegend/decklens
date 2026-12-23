// Decode each synthetic H.264 frame once. Read three variants of the same
// frame and score the first label pair offered to a lookup, without the API.
#include "index.hpp"
#include "media.hpp"
#include "vision.hpp"
#include <sstream>

using namespace dl;
int main(int argc,char** argv){
    try{
        if(argc!=3)throw Error("hud-eval VIDEO LABELS");
        Options opts;opts.live=true;opts.video=argv[1];opts.noExamples=true;
        Vision vision(opts);
        if(vision.language.find("nick/ctc")==string::npos)throw Error("No neural label model");
        std::ifstream labels(argv[2]);
        size_t count=0;
        frames(opts,[&](const Image& image){
            string row,group,layout,name,clan;
            if(!std::getline(labels,row))throw Error("More frames than labels");
            std::istringstream input(row);
            std::getline(input,group,'\t');std::getline(input,layout,'\t');
            std::getline(input,name,'\t');std::getline(input,clan);
            if(name.empty()||clan.empty()||(layout!="live"&&layout!="replay"))
                throw Error("Malformed label");
            Tracker tracker;
            PairGate gate;
            int attempts=0;
            string nick,team;
            for(int i=0;i<3;i++){
                auto reading=vision.read(image,i,{},i<2);
                if(!reading||reading->replay!=(layout=="replay")||reading->seconds!=179){
                    gate.reset();continue;
                }
                auto query=gate.select(*reading,.1*i,tracker.add(*reading,.1*i));
                if(!query)continue;
                nick=query->name;team=query->clan;
                attempts=i+1;
                break;
            }
            bool rightName=nickKey(nick)==nickKey(name),rightClan=clanKey(team)==clanKey(clan);
            cout<<row<<'\t'<<attempts<<'\t'<<rightName<<'\t'<<rightClan<<'\t'<<(rightName&&rightClan)
                <<'\t'<<nick<<'\t'<<team<<'\n';
            ++count;
            return true;
        });
        if(!count||labels.peek()!=EOF)throw Error("Missing video frames");
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}
