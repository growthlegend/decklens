#include "nickname.hpp"
#include <bit>
#include <cstring>

namespace dl {
namespace {
constexpr int height=24,margin=8,maxWidth=384;
struct Layer {
    int in,out,kernel,stride,dilation=1;
    vector<float> bias{},weights{};
    void run(const vector<float>& x,int width,vector<float>& y,bool relu)const{
        int steps=(width+stride-1)/stride;
        y.resize(steps*out);
        for(int t=0;t<steps;++t)std::copy(bias.begin(),bias.end(),y.data()+t*out);
        for(int k=0;k<kernel;++k)for(int t=0;t<steps;++t){
            int pos=t*stride+(k-kernel/2)*dilation;
            if(pos<0||pos>=width)continue;
            auto* dst=y.data()+t*out;
            for(int i=0;i<in;++i){
                float value=x[pos*in+i];
                if(value==0)continue;
                auto* weight=weights.data()+(k*in+i)*out;
                #pragma omp simd
                for(int j=0;j<out;++j)dst[j]+=value*weight[j];
            }
        }
        if(relu)for(float& v:y)v=max(0.f,v);
    }
};
template<class T> void readNumbers(std::ifstream& file,T* ptr,size_t count){
    if(!file.read(reinterpret_cast<char*>(ptr),sizeof(T)*count))throw Error("Файл модели ника обрезан.");
}
// Separable antialiased bilinear resampling, including edge renormalization.
// Vision supplies a tight 56px text body inside 14px white margins.
template<class F> void resample(int source,int dest,F add){
    float scale=float(source)/dest,support=max(1.f,scale);
    for(int j=0;j<dest;++j){
        float center=(j+.5f)*scale-.5f;
        int left=max(0,int(std::ceil(center-support)));
        int right=min(source-1,int(std::floor(center+support)));
        float sum=0;
        for(int i=left;i<=right;++i)sum+=max(0.f,support-std::abs(i-center));
        for(int i=left;i<=right;++i)add(i,j,max(0.f,support-std::abs(i-center))/sum);
    }
}
int features(const Crop& crop,vector<float>& values){
    if(crop.h!=84||crop.w<=28||crop.w>2048||crop.v.size()!=size_t(crop.w*crop.h))return 0;
    int body=crop.w-28;
    int target=max(1,int(std::lround(double(body)*height/56)));
    int visible=target+2*margin;
    if(visible>maxWidth)return 0;
    // Preserve the zero context seen in training without processing a full
    // 384px row for short nicknames. The receptive field has radius 46.
    int width=min(maxWidth,visible+48);
    vector<float> vertical(body*height);
    resample(56,height,[&](int row,int y,float weight){
        auto* line=crop.v.data()+(14+row)*crop.w+14;
        for(int x=0;x<body;++x)vertical[x*height+y]+=weight*(255-line[x])/255.f;
    });
    values.assign(width*height,0);
    resample(body,target,[&](int col,int x,float weight){
        for(int y=0;y<height;++y)values[(x+margin)*height+y]+=weight*vertical[col*height+y];
    });
    return visible;
}
Hit decode(const vector<float>& logits,int steps,const std::u32string& alphabet){
    const int count=int(alphabet.size())+1;
    int previous=0;
    std::u32string result;
    vector<float> probabilities;
    for(int t=0;t<steps;++t){
        auto* scores=logits.data()+t*count;
        int index=int(std::max_element(scores,scores+count)-scores);
        if(index){
            float denom=0;
            for(int j=0;j<count;++j)denom+=std::exp(scores[j]-scores[index]);
            if(previous!=index){
                result.push_back(alphabet[index-1]);
                probabilities.push_back(1/denom);
            }else probabilities.back()=max(probabilities.back(),1/denom);
        }
        previous=index;
    }
    // The two internal labels tell the caller to use a full script model.
    // Never return a guessed replacement for an unsupported character.
    if(result.find(U'\ue001')!=result.npos)return {"",0,"nick/han"};
    if(result.find(U'\ue002')!=result.npos)return {"",0,"nick/kor"};
    if(result.empty()||result.size()>32)return {};
    float total=0,weakest=1;
    for(float p:probabilities){total+=p;weakest=min(weakest,p);}
    int confidence=int(std::lround(100*(.7f*total/probabilities.size()+.3f*weakest)));
    return {clean(utf8(result)),confidence,"nick/ctc"};
}
}
struct NicknameNet::Impl {
    std::u32string alphabet;
    vector<Layer> layers;
    explicit Impl(const fs::path& path){
        if(std::endian::native!=std::endian::little||sizeof(float)!=4)throw Error("Формат модели ника не поддерживается.");
        std::ifstream file(path,std::ios::binary);
        char magic[8];uint32_t count=0;
        readNumbers(file,magic,8);
        readNumbers(file,&count,1);
        if(std::memcmp(magic,"DLNICK02",8)!=0||count<2||count>2048)throw Error("Неверный формат модели ника.");
        set<uint32_t> seen;
        for(uint32_t n=0;n<count;++n){
            uint32_t cp=0;readNumbers(file,&cp,1);
            if(cp<32||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff)||!seen.insert(cp).second)
                throw Error("Некорректный алфавит модели ника.");
            alphabet.push_back(cp);
        }
        if(!seen.contains(0xe001)||!seen.contains(0xe002))throw Error("В модели ника отсутствуют служебные символы.");
        layers={{24,96,5,2},{96,128,5,2},{128,192,5,1},{192,192,5,1,2},{192,192,3,1,4},{192,int(count)+1,1,1}};
        auto load=[&](vector<float>& dst,int size){
            dst.resize(size);
            readNumbers(file,dst.data(),dst.size());
            for(float v:dst)if(!std::isfinite(v)||std::abs(v)>1000)
                throw Error("Неверные веса модели ника.");
        };
        for(auto& layer:layers){
            load(layer.bias,layer.out);
            load(layer.weights,layer.in*layer.out*layer.kernel);
        }
        if(file.peek()!=std::char_traits<char>::eof())throw Error("Лишние данные в файле модели ника.");
    }
};
NicknameNet::NicknameNet(const fs::path& path):impl(std::make_unique<Impl>(path)){}
NicknameNet::~NicknameNet()=default;
Hit NicknameNet::read(const Crop& crop)const{
    vector<float> x,y;
    int visible=features(crop,x);
    if(!visible)return {};
    for(auto& layer:impl->layers){
        layer.run(x,int(x.size())/layer.in,y,&layer!=&impl->layers.back());
        x.swap(y);
    }
    return decode(x,(visible+3)/4,impl->alphabet);
}
}
