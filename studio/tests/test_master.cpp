#include <doctest.h>
#include <array>
#include <cmath>
#include <dlfcn.h>
#include <vector>
#include "studio/meter.h"
#include "studio/strip.h"
#include "engine/fx/effects.h"

using namespace ion;

TEST_CASE("studio meter: reset, linked sample peaks and relative phase") {
  ProgrammeMeter m;
  for (int i=0;i<48000;++i) m.push(0,0);
  CHECK(m.integrated() == -120);
  CHECK(m.truePeak() == 0);
  for (int i=0;i<48000;++i) {
    const float x=i%400==0 ? .5f : 0;
    m.push(x,-x);
  }
  CHECK(m.correlation() == doctest::Approx(-1));
  CHECK(m.samplePeak() == .5f);
  CHECK(m.truePeak() >= .5f);
  CHECK(m.integrated() > -70);
  m.reset();
  CHECK(m.samplePeak()==0);
  CHECK(m.integrated()==-120);
  for (int i=0;i<48000;++i) {
    const float x=i%512==0 ? .125f : 0;
    m.push(x,x);
  }
  CHECK(m.correlation() == doctest::Approx(1));
}

TEST_CASE("studio meter: optional independent libebur128 comparison on measurement data") {
  // Only the runtime is required. No deployment dependency for the DAW.
  void* lib=dlopen("libebur128.so.1",RTLD_LAZY);
  if (!lib) { MESSAGE("libebur128 unavailable"); return; }
  auto init=reinterpret_cast<void* (*)(unsigned int,unsigned long,int)>(dlsym(lib,"ebur128_init"));
  auto feed=reinterpret_cast<int (*)(void*,const float*,std::size_t)>(dlsym(lib,"ebur128_add_frames_float"));
  auto read=reinterpret_cast<int (*)(void*,double*)>(dlsym(lib,"ebur128_loudness_global"));
  auto close=reinterpret_cast<void (*)(void**)>(dlsym(lib,"ebur128_destroy"));
  REQUIRE(init != nullptr);
  REQUIRE(feed != nullptr);
  REQUIRE(read != nullptr);
  REQUIRE(close != nullptr);
  ProgrammeMeter m;
  void* ref=init(2,48000,5); // integrated (includes momentary)
  REQUIRE(ref!=nullptr);
  std::array<float,9600> block{};
  uint32_t state=1;
  for(int i=0;i<160;++i) {
    float amplitude = i<10 || i>124 ? 0.f : i<40 ? .001f : i<95 ? .13f : .05f;
    for(float& f:block) {
      state=state*1664525u+1013904223u;
      f=(static_cast<float>(state>>8)/8388608.f-1.f)*amplitude;
    }
    for(int k=0;k<4800;++k) m.push(block[2*k],block[2*k+1]);
    REQUIRE(feed(ref,block.data(),4800)==0);
    if(i>15 && i%5==0) {
      double expected=0;
      REQUIRE(read(ref,&expected)==0);
      CHECK(std::abs(m.integrated()-expected)<.05);
    }
  }
  close(&ref);
  dlclose(lib);
}

TEST_CASE("studio strip: unity, mono collapse, keyed attenuation and limiter ceiling") {
  std::array<float,kMixerParamCount> p;
  for(int i=0;i<kMixerParamCount;++i) p[i]=mixerParams()[i].def;
  StudioStrip strip;
  std::array<float,kBlockSize> l,r;
  float peaks[kTrackCount][kBlockSize]{};
  l.fill(.4f);r.fill(-.4f);
  strip.process(p.data(),l.data(),r.data(),peaks);
  CHECK(l[0]==.4f);
  p[kWidth]=0;
  strip.process(p.data(),l.data(),r.data(),peaks);
  CHECK(l.back()==0);
  CHECK(r.back()==0);
  p[kDuckSource]=2;
  p[kDuckAttack]=.1f;
  for(auto& k:peaks[1]) k=1;
  l.fill(1);r.fill(1);
  strip.process(p.data(),l.data(),r.data(),peaks);
  CHECK(strip.reduction()==doctest::Approx(6).epsilon(.001));
  Limiter limiter;
  limiter.configure(-6.f,100);
  l.fill(5);r.fill(-5);
  limiter.process(l.data(),r.data(),kBlockSize);
  CHECK(l.back()<=faderGain(-6));
  CHECK(r.back()>=-faderGain(-6));
}
