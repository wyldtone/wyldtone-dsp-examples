#include "../wyldtone_fx_common/DriveV02.h"
using namespace wyldfx;
namespace {
drive02::Processor<false> processor;
constexpr ParameterSpec P[]={
    {"drive","Drive","%",0,100,52,1},{"tone","Tone","%",0,100,55,1},
    {"tight","Bass tightness","%",0,100,55,1},{"level","Level","dB",-24,12,-3,0.5f},
    {"mix","Mix","%",0,100,100,1},{"character","Asymmetry","%",0,100,30,1},
    {"oversampling","Oversampling","",0,2,2,1,drive02::kOversamplingChoices,3}
};
}
extern "C" const char* wyldfx_name(){return "Warm Analog Drive";}
extern "C" const ParameterSpec* wyldfx_parameters(){return P;}
extern "C" int32_t wyldfx_parameter_count(){return 7;}
extern "C" void wyldfx_prepare(int32_t rate,int32_t,int32_t){processor.prepare(rate);}
extern "C" void wyldfx_process(const float* in,float* out,int32_t frames,int32_t chans){
    processor.process(in,out,frames,chans);
}

// Constant latency in all three modes keeps dry/wet and parallel paths aligned.
#ifdef __EMSCRIPTEN__
#include "wasm_plugin.h"
#define WYLDFX_LATENCY_EXPORT WASM_PLUGIN_EXPORT
#else
#define WYLDFX_LATENCY_EXPORT
#endif
extern "C" WYLDFX_LATENCY_EXPORT int32_t plugin_latency_samples(void) { return drive02::kLatency; }
extern "C" WYLDFX_LATENCY_EXPORT int32_t plugin_max_latency_samples(void) { return drive02::kLatency; }
