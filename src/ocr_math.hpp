#pragma once
#include "core.hpp"
#include <bit>
namespace dl::ocr {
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
inline void readWeights(std::ifstream& file,vector<float>& values,size_t size){
    values.resize(size);
    readNumbers(file,values.data(),size);
    for(float value:values)if(!std::isfinite(value)||std::abs(value)>1000)
        throw Error("Неверные веса модели ника.");
}
inline void checkFormat(){
    if(std::endian::native!=std::endian::little||sizeof(float)!=4)throw Error("Формат модели ника не поддерживается.");
}
inline void checkEnd(std::ifstream& file){
    if(file.peek()!=std::char_traits<char>::eof())throw Error("Лишние данные в файле модели ника.");
}
}
