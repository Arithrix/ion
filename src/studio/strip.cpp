#include "studio/strip.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace ion {
float StudioStrip::reduction() const {
  return duck_ < .99999f ? -20.f*std::log10(duck_) : 0;
}
void StudioStrip::process(const float* p,float* l,float* r,const float peaks[kTrackCount][kBlockSize]) noexcept {
  const float trim=faderGain(p[kTrim])*(p[kPolarity]>.5f ? -1.f:1.f);
  const float width=p[kWidth], mono=p[kBassMono];
  int key=static_cast<int>(p[kDuckSource])-1;
  if (trim_==1 && trim==1 && width_==1 && width==1 && mono_==0 && mono==0 && key<0 && duck_==1) return;
  const float coeff=1.f-std::exp(-2*std::numbers::pi_v<float>*p[kBassHz]/kSampleRate);
  const float threshold=faderGain(p[kDuckThreshold]), floor=faderGain(-p[kDuckDepth]);
  const float attack=1.f-std::exp(-1000.f/(p[kDuckAttack]*kSampleRate));
  const float release=1.f-std::exp(-1000.f/(p[kDuckRelease]*kSampleRate));
  for (std::size_t i=0;i<kBlockSize;++i) {
    const float k=static_cast<float>(i+1)/static_cast<float>(kBlockSize);
    float target=1;
    if (key>=0 && key<kTrackCount && peaks[key][i]>threshold)
      target=std::max(floor,threshold/peaks[key][i]);
    duck_+=(target-duck_)*(target<duck_?attack:release);
    float gain=std::lerp(trim_,trim,k)*duck_;
    float mid=(l[i]+r[i])*.5f;
    float side=(l[i]-r[i])*.5f;
    low_+=coeff*(side-low_);
    side=(side-std::lerp(mono_,mono,k)*low_)*std::lerp(width_,width,k);
    l[i]=(mid+side)*gain;
    r[i]=(mid-side)*gain;
  }
  if(key<0 && duck_>.9999f) duck_=1;  // switched off: let it release first
  trim_=trim; width_=width; mono_=mono;
}
}  // namespace ion
