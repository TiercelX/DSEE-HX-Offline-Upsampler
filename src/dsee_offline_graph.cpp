#include <windows.h>
#include <dshow.h>
#include <mmreg.h>
#include <filesystem>
#include <fstream>
#include <vector>
#include <iostream>
#include <cstring>
#include "sony_music_center.h"
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"strmiids.lib")
namespace fs = std::filesystem;

struct ISampleGrabberCB : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE SampleCB(double, IMediaSample*) = 0;
  virtual HRESULT STDMETHODCALLTYPE BufferCB(double, BYTE*, long) = 0;
};
struct ISampleGrabber : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE SetOneShot(BOOL) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetMediaType(const AM_MEDIA_TYPE*) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetConnectedMediaType(AM_MEDIA_TYPE*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetBufferSamples(BOOL) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetCurrentBuffer(long*, long*) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetCurrentSample(IMediaSample**) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetCallback(ISampleGrabberCB*, long) = 0;
};
struct GrabberCB : ISampleGrabberCB {
  ULONG refs = 1;
  std::ofstream stream;
  unsigned long long total = 0;
  bool failed = false;
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (iid == IID_IUnknown) { *out = this; AddRef(); return S_OK; }
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
  ULONG STDMETHODCALLTYPE Release() override { ULONG n = --refs; if (!n) delete this; return n; }
  HRESULT STDMETHODCALLTYPE SampleCB(double, IMediaSample*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE BufferCB(double, BYTE* p, long n) override {
    if (p && n > 0) { stream.write((const char*)p,n); if (!stream) failed=true; else total += (unsigned long long)n; }
    return S_OK;
  }
  bool open(const fs::path& p, DWORD rate, WORD channels, WORD bits) {
    stream.open(p,std::ios::binary|std::ios::trunc); if(!stream)return false;
    DWORD zero=0; WORD fmt=16, block=(WORD)(channels*bits/8); DWORD avg=rate*block;
    WAVEFORMATEX w{WAVE_FORMAT_PCM,channels,rate,avg,block,bits,0};
    stream.write("RIFF",4).write((char*)&zero,4).write("WAVEfmt ",8).write((char*)&fmt,4).write((char*)&w,16).write("data",4).write((char*)&zero,4);
    return !!stream;
  }
  void close() { stream.flush(); stream.close(); }
};

const CLSID CLS_DSEE = {0xA481D160,0xAB4D,0x4B97,{0x93,0xFE,0xC1,0xF4,0xB4,0xB7,0x81,0xDF}};
const CLSID CLS_FILTER_GRAPH = {0xE436EBB3,0x524F,0x11CE,{0x9F,0x53,0x00,0x20,0xAF,0x0B,0xA7,0x70}};
const CLSID CLS_SAMPLE_GRABBER = {0xC1F400A0,0x3F08,0x11D3,{0x9F,0x0B,0x00,0x60,0x08,0x03,0x9E,0x37}};
const CLSID CLS_NULL_RENDERER = {0xC1F400A4,0x3F08,0x11D3,{0x9F,0x0B,0x00,0x60,0x08,0x03,0x9E,0x37}};
const IID IID_DSEE_HX = {0x6AF76DBE,0x8634,0x4FD3,{0x93,0xED,0x98,0x2E,0xDE,0x1B,0xFD,0xD5}};
const IID IID_SAMPLE_GRABBER = {0x6B652FFF,0x11FE,0x4fce,{0x92,0xAD,0x02,0x66,0xB5,0xD7,0xC7,0x8F}};
using SetConfiguration = HRESULT (__stdcall*)(void*,DWORD,DWORD,DWORD,DWORD,DWORD,DWORD,DWORD,DWORD,DWORD);
using SetMode = HRESULT (__stdcall*)(void*,DWORD);
using SetOutputConfiguration = HRESULT (__stdcall*)(void*,DWORD,WORD);

static IPin* find_pin(IBaseFilter* f, PIN_DIRECTION direction) {
  IEnumPins* e = nullptr; IPin* p = nullptr; ULONG n = 0;
  if (!f || FAILED(f->EnumPins(&e))) return nullptr;
  while (e->Next(1, &p, &n) == S_OK) {
    PIN_DIRECTION got{}; p->QueryDirection(&got);
    if (got == direction) { e->Release(); return p; }
    p->Release();
  }
  e->Release(); return nullptr;
}
static void free_mt(AM_MEDIA_TYPE& mt) {
  if (mt.pbFormat) CoTaskMemFree(mt.pbFormat);
  if (mt.pUnk) mt.pUnk->Release();
  mt.pbFormat = nullptr; mt.pUnk = nullptr;
}
static bool write_wav(const fs::path& path, const std::vector<BYTE>& data,
                     DWORD rate, WORD channels, WORD bits) {
  if (data.empty()) return false;
  std::ofstream o(path, std::ios::binary);
  if (!o) return false;
  DWORD data_size = (DWORD)data.size();
  DWORD riff_size = 36 + data_size;
  WORD block = (WORD)(channels * bits / 8);
  DWORD avg = rate * block;
  WORD fmt_size = 16;
  WAVEFORMATEX w{WAVE_FORMAT_PCM,channels,rate,avg,block,bits,0};
  o.write("RIFF",4).write((char*)&riff_size,4).write("WAVEfmt ",8);
  o.write((char*)&fmt_size,4).write((char*)&w,16);
  o.write("data",4).write((char*)&data_size,4);
  o.write((const char*)data.data(), data.size());
  return !!o;
}

int wmain(int argc, wchar_t** argv) {
  if (argc < 3) { std::wcerr << L"usage: dsee_offline_graph input.wav output.wav [log.json]\n"; return 2; }
  fs::path input = argv[1], output = argv[2];
  DWORD codec_code=0, original_bitrate_kbps=0, vbr=0, config_mode=0, set_mode_value=0;
  DWORD requested_output_rate=0, requested_output_bits=0;
  bool bitrate_supplied=false;
  bool call_set_mode=true;
  for (int i=(argc>=4?4:3);i+1<argc;i+=2) {
    std::wstring k=argv[i], v=argv[i+1]; DWORD n=(DWORD)wcstoul(v.c_str(),nullptr,10);
    if(k==L"--codec-code") codec_code=n; else if(k==L"--original-bitrate-kbps") { original_bitrate_kbps=n; bitrate_supplied=true; }
    else if(k==L"--vbr") vbr=n; else if(k==L"--config-mode") config_mode=n;
    else if(k==L"--set-mode-value") set_mode_value=n; else if(k==L"--skip-set-mode") call_set_mode=false;
    else if(k==L"--output-rate") requested_output_rate=n; else if(k==L"--output-bits") requested_output_bits=n;
  }
  WAVEFORMATEX input_format{};
  WORD valid_bits = 0;
  { std::ifstream in(input, std::ios::binary); char hdr[68]{}; in.read(hdr,68);
    if (!in || memcmp(hdr,"RIFF",4)!=0 || memcmp(hdr+8,"WAVE",4)!=0 || memcmp(hdr+12,"fmt ",4)!=0) return 3;
    memcpy(&input_format, hdr+20, sizeof(WAVEFORMATEX));
    if (input_format.wFormatTag == WAVE_FORMAT_EXTENSIBLE && input_format.cbSize >= 22) memcpy(&valid_bits,hdr+38,sizeof(valid_bits));
  }
  const DWORD output_rate = requested_output_rate ? requested_output_rate
    : (input_format.nSamplesPerSec % 44100 == 0 ? 176400 : 192000);
  const WORD output_channels = input_format.nChannels;
  const WORD output_bits = requested_output_bits ? (WORD)requested_output_bits : 32;
  if (output_bits != 16 && output_bits != 24 && output_bits != 32) return 4;
  const DWORD input_bits = valid_bits ? valid_bits : input_format.wBitsPerSample;
  const DWORD input_rate = input_format.nSamplesPerSec;
  const DWORD bitrate_kbps = input_rate * input_format.nChannels * input_bits / 1000;
  if (!bitrate_supplied) original_bitrate_kbps=bitrate_kbps;
  fs::path log_path = argc >= 4 ? fs::path(argv[3]) : output;
  if (argc < 4) log_path.replace_extension(L".json");
  std::ofstream log(log_path);
  log << "{\"input_format\":{\"sample_rate\":" << input_rate
      << ",\"channels\":" << input_format.nChannels << ",\"container_bits\":" << input_format.wBitsPerSample
      << ",\"valid_bits\":" << input_bits
      << "},\"requested_output_format\":{\"sample_rate\":" << output_rate
      << ",\"channels\":" << output_channels << ",\"container_bits\":" << output_bits << "},\"config\":{\"codec_code\":"
      << codec_code << ",\"original_bitrate_kbps\":" << original_bitrate_kbps << ",\"vbr\":" << vbr
      << ",\"config_mode\":" << config_mode << ",\"call_set_mode\":" << (call_set_mode?"true":"false")
      << ",\"set_mode_value\":" << set_mode_value << "},\"steps\":["; bool first = true;
  auto record = [&](const char* name, HRESULT hr) {
    if (!first) log << ','; first = false;
    log << "{\"step\":\"" << name << "\",\"hresult\":" << (long)hr << "}";
  };
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ACTCTXW act{sizeof(act)};
  const fs::path manifest = music_center_manifest();
  act.lpSource = manifest.c_str();
  HANDLE act_handle = manifest.empty() ? INVALID_HANDLE_VALUE : CreateActCtxW(&act); ULONG_PTR cookie = 0;
  HRESULT hr = act_handle == INVALID_HANDLE_VALUE ? HRESULT_FROM_WIN32(manifest.empty() ? ERROR_PATH_NOT_FOUND : GetLastError())
    : ActivateActCtx(act_handle, &cookie) ? S_OK : E_FAIL;
  record("manifest", hr);

  IGraphBuilder* graph = nullptr; IBaseFilter *source = nullptr, *dsee = nullptr;
  IBaseFilter *grab_filter = nullptr, *null_filter = nullptr; ISampleGrabber* grab = nullptr;
  IMediaControl* control = nullptr; IMediaEvent* event = nullptr; IMediaFilter* media_filter = nullptr; GrabberCB* callback = new GrabberCB();
  fs::path temp_output = output; temp_output += L".tmp";
  if (!callback->open(temp_output,output_rate,output_channels,output_bits)) { record("open_temp",E_FAIL); }
  if (SUCCEEDED(hr)) hr = CoCreateInstance(CLS_FILTER_GRAPH,nullptr,CLSCTX_INPROC_SERVER,
                                            IID_IGraphBuilder,(void**)&graph);
  record("graph",hr);
  if (SUCCEEDED(hr)) hr = graph->AddSourceFilter(input.c_str(),L"Source",&source);
  record("source",hr);
  if (SUCCEEDED(hr)) hr = CoCreateInstance(CLS_DSEE,nullptr,CLSCTX_INPROC_SERVER,
                                            IID_IBaseFilter,(void**)&dsee);
  if (SUCCEEDED(hr)) hr = graph->AddFilter(dsee,L"DSEE HX");
  record("dsee_add",hr);
  if (SUCCEEDED(hr)) {
    void* private_iface = nullptr;
    hr = dsee->QueryInterface(IID_DSEE_HX,&private_iface); record("dsee_qi",hr);
    if (SUCCEEDED(hr)) {
      void** vtable = *(void***)private_iface;
      hr = ((SetConfiguration)vtable[3])(private_iface,config_mode,input_format.nChannels,codec_code,input_rate,output_rate,input_bits,output_bits,vbr,original_bitrate_kbps);
      record("SetConfiguration",hr);
      if (call_set_mode) { if (SUCCEEDED(hr)) hr = ((SetMode)vtable[4])(private_iface,set_mode_value); record("SetMode",hr); }
      else record("SetMode_skipped",S_FALSE);
      if (SUCCEEDED(hr)) hr = ((SetOutputConfiguration)vtable[5])(private_iface,output_rate,output_bits);
      record("SetOutputConfiguration",hr);
      ((IUnknown*)private_iface)->Release();
    }
  }
  if (SUCCEEDED(hr)) hr = CoCreateInstance(CLS_SAMPLE_GRABBER,nullptr,CLSCTX_INPROC_SERVER,
                                            IID_IBaseFilter,(void**)&grab_filter);
  if (SUCCEEDED(hr)) hr = graph->AddFilter(grab_filter,L"SampleGrabber");
  if (SUCCEEDED(hr)) hr = grab_filter->QueryInterface(IID_SAMPLE_GRABBER,(void**)&grab);
  if (SUCCEEDED(hr)) {
    WAVEFORMATEX w{WAVE_FORMAT_PCM,output_channels,output_rate,output_rate*output_channels*output_bits/8,(WORD)(output_channels*output_bits/8),output_bits,0}; AM_MEDIA_TYPE mt{};
    mt.majortype = MEDIATYPE_Audio; mt.subtype = MEDIASUBTYPE_PCM;
    mt.formattype = FORMAT_WaveFormatEx; mt.cbFormat = sizeof(w); mt.pbFormat = (BYTE*)&w;
    hr = grab->SetMediaType(&mt); record("grabber_media_type",hr);
  }
  if (SUCCEEDED(hr)) hr = grab->SetCallback(callback,1);
  record("grabber",hr);
  if (SUCCEEDED(hr)) hr = CoCreateInstance(CLS_NULL_RENDERER,nullptr,CLSCTX_INPROC_SERVER,
                                            IID_IBaseFilter,(void**)&null_filter);
  if (SUCCEEDED(hr)) hr = graph->AddFilter(null_filter,L"Null Renderer");
  record("null_renderer",hr);

  IPin *source_out=find_pin(source,PINDIR_OUTPUT), *dsee_in=find_pin(dsee,PINDIR_INPUT);
  IPin *dsee_out=find_pin(dsee,PINDIR_OUTPUT), *grab_in=find_pin(grab_filter,PINDIR_INPUT);
  IPin *grab_out=find_pin(grab_filter,PINDIR_OUTPUT), *null_in=find_pin(null_filter,PINDIR_INPUT);
  if (SUCCEEDED(hr)) hr = graph->Connect(source_out,dsee_in); record("connect_source_dsee",hr);
  if (SUCCEEDED(hr)) hr = graph->Connect(dsee_out,grab_in); record("connect_dsee_grabber",hr);
  if (SUCCEEDED(hr)) hr = graph->Connect(grab_out,null_in); record("connect_grabber_null",hr);
  if (source_out) source_out->Release(); if (dsee_in) dsee_in->Release();
  if (dsee_out) dsee_out->Release(); if (grab_in) grab_in->Release();
  if (grab_out) grab_out->Release(); if (null_in) null_in->Release();
  if (SUCCEEDED(hr)) hr = graph->QueryInterface(IID_IMediaControl,(void**)&control);
  if (SUCCEEDED(hr)) hr = graph->QueryInterface(IID_IMediaEvent,(void**)&event);
  if (SUCCEEDED(hr)) { HRESULT mfhr=graph->QueryInterface(IID_IMediaFilter,(void**)&media_filter); record("media_filter_qi",mfhr); if(SUCCEEDED(mfhr)) { HRESULT sync_hr=media_filter->SetSyncSource(nullptr); record("set_sync_source_null",sync_hr); } }
  if (SUCCEEDED(hr)) hr = control->Run(); record("run",hr);
  if (SUCCEEDED(hr)) {
    long code=0; HRESULT wait_hr = event->WaitForCompletion(600000,&code); record("wait",wait_hr);
    if (FAILED(wait_hr)) hr = wait_hr; else if (code != EC_COMPLETE) hr = E_FAIL;
  }
  if (control) control->Stop();
  AM_MEDIA_TYPE connected{}; HRESULT format_hr = grab ? grab->GetConnectedMediaType(&connected) : E_POINTER;
  record("format",format_hr);
  callback->close();
  bool success = SUCCEEDED(hr) && SUCCEEDED(format_hr) && callback->total > 0 && !callback->failed;
  if (success) {
    std::fstream patch(temp_output,std::ios::in|std::ios::out|std::ios::binary);
    DWORD data_size=(DWORD)callback->total, riff_size=36+data_size;
    patch.seekp(4); patch.write((char*)&riff_size,4); patch.seekp(40); patch.write((char*)&data_size,4); patch.close();
    if (!MoveFileExW(temp_output.c_str(),output.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) success=false;
  }
  log << "],\"sample_bytes\":" << callback->total << ",\"success\":" << (success ? "true" : "false") << "}\n";
  free_mt(connected);
  if (media_filter) media_filter->Release(); if (event) event->Release(); if (control) control->Release(); if (grab) grab->Release();
  if (source) source->Release(); if (dsee) dsee->Release(); if (grab_filter) grab_filter->Release();
  if (null_filter) null_filter->Release(); if (graph) graph->Release(); callback->Release();
  if (act_handle != INVALID_HANDLE_VALUE) { if(cookie) DeactivateActCtx(0,cookie); ReleaseActCtx(act_handle); }
  CoUninitialize(); return success ? 0 : 5;
}
