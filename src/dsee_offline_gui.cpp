#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <mmreg.h>
#include <commdlg.h>
#include <filesystem>
#include <string>
#include <fstream>
#include <vector>
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <cmath>
#include <cctype>
#include <cwctype>
#include <thread>
#include <atomic>
#include <commctrl.h>
#include "sony_music_center.h"
#include "dsee_offline_ui.h"
#pragma comment(lib,"shell32.lib")
namespace fs=std::filesystem; HWND status_label; std::wstring last_summary;std::atomic_bool cancel_requested{false};
int selected_format=0;
int selected_output_rate=0; // 0 = automatic 2x family rate
int selected_output_bits=24;
bool selected_write_logs=false;
constexpr int dsee_config_mode=1;
std::wstring q(const std::wstring&s){return L"\""+s+L"\"";}
fs::path appdir(){wchar_t b[32768];DWORD n=GetModuleFileNameW(nullptr,b,32768);return n?fs::path(b).parent_path():fs::current_path();}
fs::path tool(){
  wchar_t buffer[32768]{};
  const DWORD length=GetEnvironmentVariableW(L"DSEE_FFMPEG_PATH",buffer,ARRAYSIZE(buffer));
  if(length&&length<ARRAYSIZE(buffer)){
    fs::path candidate=buffer;
    std::error_code error;
    if(fs::is_directory(candidate,error))candidate/=L"ffmpeg.exe";
    if(fs::is_regular_file(candidate,error))return candidate;
  }
  const auto bundled=appdir()/L"ffmpeg.exe";
  std::error_code error;
  return fs::is_regular_file(bundled,error)?bundled:fs::path{};
}
int run(const fs::path&e,const std::wstring&a,const fs::path&stdout_path={}){STARTUPINFOW s{sizeof(s)};s.dwFlags=STARTF_USESHOWWINDOW;s.wShowWindow=SW_HIDE;SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};HANDLE capture=INVALID_HANDLE_VALUE;if(!stdout_path.empty()){capture=CreateFileW(stdout_path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(capture==INVALID_HANDLE_VALUE)return -1;s.dwFlags|=STARTF_USESTDHANDLES;s.hStdOutput=capture;s.hStdError=capture;s.hStdInput=GetStdHandle(STD_INPUT_HANDLE);}PROCESS_INFORMATION p{};std::wstring c=q(e.wstring())+L" "+a;if(!CreateProcessW(nullptr,c.data(),0,0,TRUE,CREATE_NO_WINDOW,0,0,&s,&p)){if(capture!=INVALID_HANDLE_VALUE)CloseHandle(capture);return -1;}if(capture!=INVALID_HANDLE_VALUE)CloseHandle(capture);DWORD w=WAIT_TIMEOUT,x=1;for(int i=0;i<2400;i++){w=WaitForSingleObject(p.hProcess,250);if(w==WAIT_OBJECT_0)break;if(cancel_requested.load()){TerminateProcess(p.hProcess,122);WaitForSingleObject(p.hProcess,5000);CloseHandle(p.hThread);CloseHandle(p.hProcess);return -3;}}if(w==WAIT_TIMEOUT){TerminateProcess(p.hProcess,124);WaitForSingleObject(p.hProcess,5000);CloseHandle(p.hThread);CloseHandle(p.hProcess);return -2;}GetExitCodeProcess(p.hProcess,&x);CloseHandle(p.hThread);CloseHandle(p.hProcess);return (int)x;}
void text(const std::wstring&s){if(status_label)SetWindowTextW(status_label,s.c_str());}
fs::path pick(bool save){wchar_t b[4096]{};OPENFILENAMEW o{sizeof(o)};o.hwndOwner=GetParent(status_label);o.lpstrFile=b;o.nMaxFile=4096;o.lpstrFilter=L"支持的音频（MP3 / Opus / AAC-LC / ALAC / FLAC）\0*.mp3;*.aac;*.m4a;*.alac;*.flac;*.opus;*.ogg;*.oga;*.webm\0所有文件\0*.*\0";o.Flags=OFN_PATHMUSTEXIST|OFN_HIDEREADONLY;if(save){o.lpstrFilter=selected_format==0?L"FLAC files\0*.flac\0":selected_format==2?L"ALAC files\0*.m4a\0":L"WAV files\0*.wav\0";o.lpstrDefExt=selected_format==0?L"flac":selected_format==2?L"m4a":L"wav";o.Flags|=OFN_OVERWRITEPROMPT;return GetSaveFileNameW(&o)?fs::path(b):fs::path();}return GetOpenFileNameW(&o)?fs::path(b):fs::path();}
struct SourceFormat{DWORD rate=0;WORD bits=0;DWORD bitrate=0;bool packet_estimate=false;bool vbr=true;std::string codec;std::string profile;};
std::string value(const std::string&s,const char*key){std::string p=std::string(key)+"=";auto at=s.find(p);if(at==std::string::npos)return{};at+=p.size();auto end=s.find_first_of("\r\n",at);return s.substr(at,end-at);}
bool numeric(const std::string&s){return !s.empty()&&std::all_of(s.begin(),s.end(),[](unsigned char c){return c>='0'&&c<='9';});}
#if 0
SourceFormat probe(const fs::path&ff,const fs::path&in,const fs::path&meta){SourceFormat f{};fs::path fp=ff.parent_path()/L"ffprobe.exe";if(!fs::exists(fp))return f;int e=run(fp,L"-v error -select_streams a:0 -show_entries stream=codec_name,profile,sample_rate,bit_rate,bits_per_sample,bits_per_raw_sample:packet=size:format=duration -of default=noprint_wrappers=1 "+q(in.wstring()),meta);if(e)return f;std::ifstream i(meta);std::string s((std::istreambuf_iterator<char>(i)),{});f.codec=value(s,"codec_name");f.profile=value(s,"profile");auto r=value(s,"sample_rate"),br=value(s,"bit_rate"),raw=value(s,"bits_per_raw_sample"),bits=value(s,"bits_per_sample");if(numeric(r))f.rate=(DWORD)std::stoul(r);if(numeric(br))f.bitrate=(DWORD)(std::stoul(br)/1000);auto dur=value(s,"duration");unsigned long long packet_bytes=0;size_t pos=0;while((pos=s.find("size=",pos))!=std::string::npos){pos+=5;size_t end=s.find_first_of("\\r\\n",pos);auto z=s.substr(pos,end-pos);if(numeric(z))packet_bytes+=std::stoull(z);if(end==std::string::npos)break;pos=end;}if(numeric(dur)&&std::stod(dur)>0&&packet_bytes)f.bitrate=(DWORD)((packet_bytes*8.0/std::stod(dur))/1000.0);std::string chosen=numeric(raw)&&raw!="0"?raw:bits;if(numeric(chosen))f.bits=(WORD)std::stoul(chosen);return f;}
#endif
SourceFormat probe(const fs::path&ff,const fs::path&in,const fs::path&meta){
  SourceFormat f{};fs::path fp=ff.parent_path()/L"ffprobe.exe";if(!fs::exists(fp))return f;
  int e=run(fp,L"-v error -select_streams a:0 -show_entries stream=codec_name,profile,sample_rate,bit_rate,bits_per_sample,bits_per_raw_sample -of default=noprint_wrappers=1 "+q(in.wstring()),meta);if(e)return f;
  std::ifstream i(meta);std::string s((std::istreambuf_iterator<char>(i)),{});f.codec=value(s,"codec_name");f.profile=value(s,"profile");
  auto r=value(s,"sample_rate"),br=value(s,"bit_rate"),raw=value(s,"bits_per_raw_sample"),bits=value(s,"bits_per_sample");if(numeric(r))f.rate=(DWORD)std::stoul(r);if(numeric(br))f.bitrate=(DWORD)(std::stoul(br)/1000);
  std::string chosen=numeric(raw)&&raw!="0"?raw:bits;if(numeric(chosen))f.bits=(WORD)std::stoul(chosen);
  // Measure the audio payload and distinguish MP3 frame padding from variable bitrate.
  if(f.codec=="opus"||f.codec=="mp3"){
    e=run(fp,L"-v error -select_streams a:0 -show_packets -show_entries packet=size,duration_time -of compact=p=0:nk=0 "+q(in.wstring()),meta);
    if(!e){
      std::ifstream packets(meta);std::string line;double duration=0;
      unsigned long long bytes=0,min_size=0,max_size=0;
      while(std::getline(packets,line)){
        std::replace(line.begin(),line.end(),'|','\n');
        auto size=value(line,"size"),time=value(line,"duration_time");
        if(numeric(size)&&!time.empty()&&time!="N/A"){
          try{
            const double seconds=std::stod(time);
            const auto packet_size=std::stoull(size);
            if(seconds<=0||!packet_size)continue;
            bytes+=packet_size;
            duration+=seconds;
            min_size=min_size?std::min(min_size,packet_size):packet_size;
            max_size=std::max(max_size,packet_size);
          }catch(...){}
        }
      }
      if(duration>0&&bytes){
        if(f.codec=="mp3")f.vbr=max_size-min_size>1;
        const double kbps=bytes*8.0/duration/1000.0;
        if(f.vbr||!f.bitrate){
          f.bitrate=static_cast<DWORD>(f.vbr?kbps:std::round(kbps));
          f.packet_estimate=true;
        }
      }
    }
  }
  return f;
}
DWORD prepared_rate(DWORD source){if(source==44100||source==48000||source==88200||source==96000||source==176400||source==192000)return source;if(source&&source%44100==0)return 44100;if(source&&source%48000==0)return 48000;return source&&labs((long)source-44100)<labs((long)source-48000)?44100:48000;}
std::wstring input_extension(const fs::path& path){
  auto ext=path.extension().wstring();
  std::transform(ext.begin(),ext.end(),ext.begin(),[](wchar_t ch){return (wchar_t)towlower(ch);});
  return ext;
}
bool opus_extension(const std::wstring& ext){
  return ext==L".opus"||ext==L".ogg"||ext==L".oga"||ext==L".webm";
}
DWORD output_rate(DWORD input,int choice){
  return choice>0?(DWORD)choice:input*2;
}
bool supported_output_rate(DWORD input,DWORD output){
  // Empirical graph matrix; never exceed the user-approved 4x ceiling.
  if(output<=input||output>(unsigned long long)input*4)return false;
  if(input==44100)return output==88200||output==176400;
  if(input==48000)return output==96000||output==192000;
  if(input==88200)return output==96000||output==176400||output==192000||output==352800;
  if(input==96000)return output==176400||output==192000||output==352800||output==384000;
  return false;
}
DWORD probe_rate_only(const fs::path&in,size_t index){
  auto ff=tool();if(ff.empty())return 0;fs::path fp=ff.parent_path()/L"ffprobe.exe";if(!fs::exists(fp))return 0;
  fs::path dir=fs::temp_directory_path()/L"DSEE-Capture";fs::create_directories(dir);fs::path meta=dir/(L"rate-check-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(index)+L".txt");
  int e=run(fp,L"-v error -select_streams a:0 -show_entries stream=sample_rate -of default=noprint_wrappers=1:nokey=1 "+q(in.wstring()),meta);if(e){DeleteFileW(meta.c_str());return 0;}
  std::ifstream f(meta);std::string s((std::istreambuf_iterator<char>(f)),{});DeleteFileW(meta.c_str());while(!s.empty()&&std::isspace((unsigned char)s.back()))s.pop_back();return numeric(s)?(DWORD)std::stoul(s):0;
}
WORD prepared_bits(WORD source){return source==24||source==32?source:16;}
const wchar_t* pcm_codec(WORD bits){return bits==24?L"pcm_s24le":bits==32?L"pcm_s32le":L"pcm_s16le";}
const wchar_t* raw_format(WORD bits){return bits==24?L"s24le":bits==32?L"s32le":L"s16le";}
bool wrap(const fs::path&r,const fs::path&wav,DWORD rate,WORD valid_bits){std::ifstream i(r,std::ios::binary);if(!i)return false;std::vector<char>d((std::istreambuf_iterator<char>(i)),{});if(d.empty()||d.size()>0xffffffffu)return false;std::ofstream o(wav,std::ios::binary);if(!o)return false;DWORD n=(DWORD)d.size();WORD channels=2,container_bits=valid_bits>16?valid_bits:16,block=(WORD)(channels*container_bits/8);DWORD avg=rate*block;if(valid_bits==16){DWORD riff=36+n;WORD fmt=16;WAVEFORMATEX w{WAVE_FORMAT_PCM,channels,rate,avg,block,container_bits,0};o.write("RIFF",4).write((char*)&riff,4).write("WAVEfmt ",8).write((char*)&fmt,4).write((char*)&w,16);}else{static const GUID pcm={0x00000001,0x0000,0x0010,{0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};DWORD riff=60+n,fmt=40;WAVEFORMATEXTENSIBLE w{};w.Format={WAVE_FORMAT_EXTENSIBLE,channels,rate,avg,block,container_bits,22};w.Samples.wValidBitsPerSample=valid_bits;w.dwChannelMask=3;w.SubFormat=pcm;o.write("RIFF",4).write((char*)&riff,4).write("WAVEfmt ",8).write((char*)&fmt,4).write((char*)&w,40);}o.write("data",4).write((char*)&n,4).write(d.data(),d.size());return !!o;}
std::string read_all(const fs::path&p){std::ifstream i(p);return std::string((std::istreambuf_iterator<char>(i)),{});}
#if 0
bool measure_peak(const fs::path&ff,const fs::path&input,double&peak,const fs::path&log){int e=run(ff,L"-hide_banner -i "+q(input.wstring())+L" -af ebur128=peak=true:framelog=verbose -f null NUL",log);if(e)return false;std::string s=read_all(log);size_t p=s.rfind("Peak:");if(p==std::string::npos)return false;p=s.find_first_of("-0123456789",p+5);if(p==std::string::npos)return false;try{peak=std::stod(s.substr(p));}catch(...){return false;}return true;}
int convert(const fs::path&in,const fs::path&out,int seconds=0){auto ff=tool();if(ff.empty())return 10;fs::path meta=out;meta+=L".probe.txt";SourceFormat source=probe(ff,in,meta);DeleteFileW(meta.c_str());if(!source.rate)return 12;DWORD rate=prepared_rate(source.rate),out_rate=output_rate(rate);WORD wanted_bits=prepared_bits(source.bits),used_bits=wanted_bits;int mapped_codec=source.codec=="aac"&&source.profile=="LC"?3:source.codec=="alac"?101:source.codec=="flac"?101:-1;if(mapped_codec<0)return 13;if(source.codec=="flac")wanted_bits=used_bits=32;DWORD selected_bitrate=source.codec=="alac"?1034:source.codec=="flac"?0:source.bitrate;fs::path raw=out;raw+=L".input.pcm";fs::path tmp=out;tmp+=L".input.wav";fs::path graph_log=out;graph_log+=L".graph.json";fs::path peak_log=out;peak_log+=L".peak.txt";double input_peak=0,output_peak=0,applied_gain=0;const double target_peak=-1.5;std::wstring limit=seconds>0?L" -t "+std::to_wstring(seconds):L"";auto attempt=[&](WORD bits){DeleteFileW(raw.c_str());DeleteFileW(tmp.c_str());int e=run(ff,L"-y -i "+q(in.wstring())+L" -map 0:a:0 -vn -c:a "+pcm_codec(bits)+L" -ar "+std::to_wstring(rate)+L" -ac 2 -f "+raw_format(bits)+limit+L" "+q(raw.wstring()));if(e)return e;if(!wrap(raw,tmp,rate,bits))return 11;if(!measure_peak(ff,tmp,input_peak,peak_log))return 14;applied_gain=input_peak>target_peak?target_peak-input_peak-1.2:0;if(applied_gain<0){int atten_e=run(ff,L"-y -i "+q(in.wstring())+L" -map 0:a:0 -vn -af volume="+std::to_wstring(applied_gain)+L" -c:a "+pcm_codec(bits)+L" -ar "+std::to_wstring(rate)+L" -ac 2 -f "+raw_format(bits)+limit+L" "+q(raw.wstring()));if(atten_e)return atten_e;if(!wrap(raw,tmp,rate,bits))return 11;}fs::path exe=appdir()/L"dsee_offline_graph.exe";return run(exe,q(tmp.wstring())+L" "+q(out.wstring())+L" "+q(graph_log.wstring())+L" --config-mode 1 --codec-code "+std::to_wstring(mapped_codec)+L" --original-bitrate-kbps "+std::to_wstring(selected_bitrate)+L" --vbr 1 --skip-set-mode 1");};int e=attempt(used_bits);bool output_peak_ok=e==0&&measure_peak(ff,out,output_peak,peak_log)&&output_peak<=-1.0;if(e==0&&!output_peak_ok)e=15;std::string graph=read_all(graph_log);if(graph.empty())graph="null";fs::path log=out;log.replace_extension(L".dsee.json");std::ofstream j(log);j<<"{\"input_true_peak_dbfs\":"<<input_peak<<",\"applied_gain_db\":"<<applied_gain<<",\"target_input_true_peak_dbfs\":"<<target_peak<<",\"output_true_peak_dbfs\":"<<(output_peak_ok?std::to_string(output_peak):"null")<<",\"clipping\":"<<(output_peak_ok&&output_peak>0?"true":"false")<<",\"warning\":\""<<(output_peak_ok?"":"peak measurement failed")<<"\",\"source\":{\"codec\":\""<<source.codec<<"\",\"profile\":\""<<source.profile<<"\",\"sample_rate\":"<<source.rate<<",\"bit_rate_kbps\":"<<source.bitrate<<",\"bits_per_sample\":"<<source.bits<<"},\"mapping\":{\"selected_codec\":"<<mapped_codec<<",\"config_mode\":1,\"selected_bitrate_kbps\":"<<selected_bitrate<<",\"call_set_mode\":false,\"provenance\":\"confirmed Music Center slot3 mapping; AAC-LC runtime-captured at 256 and Bilibili 210 kbps; bitrate packet-derived per source; ALAC/FLAC mapping 101\"},\"prepared_input\":{\"sample_rate\":"<<rate<<",\"channels\":2,\"requested_bits\":"<<wanted_bits<<",\"used_bits\":"<<used_bits<<",\"bit_depth_fallback\":false},\"output\":{\"sample_rate\":"<<out_rate<<",\"channels\":2,\"container_bits\":32},\"graph\":"<<graph<<",\"success\":"<<(e==0?"true":"false")<<"}\n";DeleteFileW(raw.c_str());DeleteFileW(tmp.c_str());DeleteFileW(graph_log.c_str());last_summary=std::to_wstring(source.rate)+L" Hz/"+std::to_wstring(source.bits?source.bits:16)+L" bit → "+std::to_wstring(out_rate)+L" Hz/32 bit";return e;}
#endif

struct PeakStats{double sample=0.0;double true_peak=0.0;bool ok=false;};
bool parse_peak(const std::string&s,size_t summary,const char*label,double&out){size_t section=s.find(label,summary);if(section==std::string::npos)return false;size_t p=s.find("Peak:",section);if(p==std::string::npos)return false;try{out=std::stod(s.substr(p+5));return std::isfinite(out)||(std::isinf(out)&&out<0.0);}catch(...){return false;}}
PeakStats measure_peak(const fs::path&ff,const fs::path&input,const fs::path&log){PeakStats result{};int e=run(ff,L"-hide_banner -nostats -i "+q(input.wstring())+L" -map 0:a:0 -vn -af ebur128=peak=true+sample:framelog=verbose -f null NUL",log);if(e)return result;std::string s=read_all(log);size_t summary=s.rfind("Summary:");if(summary==std::string::npos)return result;result.ok=parse_peak(s,summary,"Sample peak:",result.sample)&&parse_peak(s,summary,"True peak:",result.true_peak);return result;}
std::wstring db_arg(double value){std::wostringstream s;s<<std::fixed<<std::setprecision(3)<<value<<L"dB";return s.str();}
std::string number_or_null(bool ok,double value){if(!ok||!std::isfinite(value))return "null";std::ostringstream s;s<<std::fixed<<std::setprecision(3)<<value;return s.str();}

struct ConversionWorkspace {
  fs::path directory;

  ~ConversionWorkspace(){
    if(!directory.empty()){std::error_code ignored;fs::remove_all(directory,ignored);}
  }
};

int convert(const fs::path&in,fs::path out,int seconds,int format,const fs::path&log_dir_arg,int output_rate_choice=selected_output_rate,int output_bits=selected_output_bits,bool write_logs=selected_write_logs,int format_tag=-1,bool replace_output=true){
  if(cancel_requested.load())return -3;
  auto ff=tool();if(ff.empty())return 10;
  std::error_code ec;
  if(!fs::is_regular_file(music_center_manifest(),ec))return 22;
  if(!fs::is_regular_file(appdir()/L"dsee_offline_graph.exe",ec))return -1;
  out=fs::absolute(out,ec);if(ec)return 11;
  if(fs::equivalent(in,out,ec))return 23;
  GUID id{};wchar_t id_text[40]{};
  if(FAILED(CoCreateGuid(&id))||!StringFromGUID2(id,id_text,40))return 11;
  fs::path work_dir=fs::temp_directory_path(ec);if(ec)return 11;
  work_dir=work_dir/L"DSEE-Capture"/id_text;
  if(!fs::create_directories(work_dir,ec))return 11;
  ConversionWorkspace workspace{work_dir};
  if(status_label)SetWindowTextW(status_label,(L"正在处理："+in.filename().wstring()).c_str());
  fs::create_directories(out.parent_path(),ec);if(ec)return 11;
  const fs::path log_dir=work_dir/L"logs";
  fs::create_directories(log_dir,ec);if(ec)return 11;
  const fs::path log_destination=log_dir_arg.empty()?out.parent_path():log_dir_arg;
  if(write_logs){fs::create_directories(log_destination,ec);if(ec)return 11;}
  fs::path meta=work_dir/L"probe.txt";SourceFormat source=probe(ff,in,meta);
  if(cancel_requested.load())return -3;
  if(!source.rate)return 12;
  if(opus_extension(input_extension(in))&&source.codec!="opus")return 20;
  if(source.rate>=176400)return 17;
  DWORD rate=prepared_rate(source.rate),out_rate=output_rate(rate,output_rate_choice);WORD wanted_bits=prepared_bits(source.bits),used_bits=wanted_bits;
  if(!supported_output_rate(rate,out_rate))return 19;
  if(status_label)SetWindowTextW(status_label,(L"正在处理："+in.filename().wstring()+L"；输出 "+std::to_wstring(out_rate)+L" Hz / "+(format==1?L"32 bit 浮点 WAV":L"24 bit 整数") ).c_str());
  int mapped_codec=source.codec=="opus"?16:source.codec=="mp3"?2:source.codec=="aac"&&source.profile=="LC"?3:source.codec=="alac"?101:source.codec=="flac"?101:-1;if(mapped_codec<0)return 13;
  const int selected_codec=format_tag<0?mapped_codec:format_tag;
  if(source.codec=="flac")wanted_bits=used_bits=32;
  if(source.codec=="opus"||source.codec=="mp3")wanted_bits=used_bits=24;
  const bool pcm_opus=source.codec=="opus"&&(selected_codec==16||selected_codec==101);
  const DWORD selected_bitrate=pcm_opus||source.codec=="flac"?0:source.bitrate;
  const int vbr=!pcm_opus&&source.vbr;
  const fs::path float_wav=work_dir/L"input-float.wav",raw=work_dir/L"input.pcm",tmp=work_dir/L"input.wav";
  const fs::path graph_out=work_dir/L"dsee-stage.wav",graph_log=work_dir/L"graph.json";
  fs::path pre_log=log_dir/(out.filename().wstring()+L".peak-pre.txt");fs::path submitted_log=log_dir/(out.filename().wstring()+L".peak-submitted.txt");
  const double target_input=-0.1,target_output=-0.1,meter_guard=0.1,clipped_step=1.2;const int max_passes=6;
  std::wstring limit=seconds>0?L" -t "+std::to_wstring(seconds):L"";PeakStats pre{},submitted{},output_stats{};double applied_gain=0.0;int passes=0,e=0;bool output_measured=false,success=false;
  auto prepare=[&](double gain){std::wstring filter=gain<0?L" -af volume="+db_arg(gain):L"";int r=run(ff,L"-y -i "+q(in.wstring())+L" -map 0:a:0 -vn"+filter+L" -c:a pcm_f32le -ar "+std::to_wstring(rate)+L" -ac 2 -f wav"+limit+L" "+q(float_wav.wstring()));if(r)return r;r=run(ff,L"-y -i "+q(float_wav.wstring())+L" -c:a "+pcm_codec(used_bits)+L" -f "+raw_format(used_bits)+L" "+q(raw.wstring()));if(r)return r;return wrap(raw,tmp,rate,used_bits)?0:11;};
  e=prepare(0.0);if(!e){pre=measure_peak(ff,float_wav,pre_log);if(!pre.ok)e=14;}
  if(!e&&pre.true_peak>target_input)applied_gain=target_input-pre.true_peak-meter_guard;
  for(int pass=1;!e&&pass<=max_passes;pass++){
    passes=pass;if(applied_gain<0.0){e=prepare(applied_gain);if(e)break;}
    submitted=measure_peak(ff,float_wav,submitted_log);if(!submitted.ok){e=14;break;}
    if(submitted.true_peak>target_input){applied_gain+=target_input-submitted.true_peak-meter_guard;pass--;continue;}
    fs::path exe=appdir()/L"dsee_offline_graph.exe";DeleteFileW(graph_log.c_str());e=run(exe,q(tmp.wstring())+L" "+q(graph_out.wstring())+L" "+q(graph_log.wstring())+L" --config-mode "+std::to_wstring(dsee_config_mode)+L" --codec-code "+std::to_wstring(selected_codec)+L" --original-bitrate-kbps "+std::to_wstring(selected_bitrate)+L" --vbr "+std::to_wstring(vbr)+L" --skip-set-mode 1 --output-rate "+std::to_wstring(out_rate)+L" --output-bits "+std::to_wstring(output_bits));if(e)break;
    fs::path output_log=log_dir/(out.filename().wstring()+L".peak-output-pass"+std::to_wstring(pass)+L".txt");output_stats=measure_peak(ff,graph_out,output_log);output_measured=output_stats.ok;if(!output_measured){e=15;break;}
    if(output_stats.true_peak<=target_output&&output_stats.sample<0.0){success=true;break;}
    double correction=target_output-output_stats.true_peak-meter_guard;if(output_stats.sample>=0.0||output_stats.true_peak>=0.0)correction=std::min(correction,-clipped_step);else correction=std::min(correction,-meter_guard);applied_gain+=correction;
  }
  if(cancel_requested.load())e=-3;
  if(!e&&!success)e=16;
  if(!e&&success){
    fs::path cover_path=in.parent_path()/L"cover.jpg";if(!fs::exists(cover_path))cover_path=in.parent_path()/L"folder.jpg";
    bool have_sidecar=(format!=1)&&fs::exists(cover_path);
    std::wstring mux=format==0?L" -c:a flac -compression_level 12 -f flac":format==2?L" -c:a alac -f ipod":L" -c:a copy -f wav";
    fs::path encode_log=log_dir/(out.filename().wstring()+L".encode.log");
    const fs::path staged=out.parent_path()/(std::wstring(L".dsee-")+id_text+L".tmp");
    const std::wstring target=L" "+q(staged.wstring());
    const std::wstring inputs=L"-y -i "+q(graph_out.wstring())+L" -i "+q(in.wstring());
    const std::wstring maps=L" -map 0:a:0 -map_metadata 1";
    const std::wstring base=inputs+maps;
    auto can_retry=[](int code){return code!=0&&code!=-1&&code!=-2&&code!=-3;};
    if(format==1)e=run(ff,base+L" -vn -c:a pcm_f32le -f wav"+target,encode_log);
    else{
      // A WebM movie can contain real video as well as Opus audio.
      const wchar_t* cover=source.codec=="opus"?L" -map 1:v:disp:attached_pic":L" -map 1:v:0";
      e=run(ff,base+cover+L" -c:v copy -disposition:v:0 attached_pic "+mux+target,encode_log);
      if(can_retry(e)&&have_sidecar)e=run(ff,inputs+L" -i "+q(cover_path.wstring())+maps+L" -map 2:v:0 -c:v copy -disposition:v:0 attached_pic "+mux+target,encode_log);
      if(can_retry(e))e=run(ff,base+L" -vn "+mux+target,encode_log);
    }
    if(cancel_requested.load())e=-3;
    if(!e&&!MoveFileExW(staged.c_str(),out.c_str(),MOVEFILE_WRITE_THROUGH|(replace_output?MOVEFILE_REPLACE_EXISTING:0))){
      const DWORD error=GetLastError();
      e=!replace_output&&(error==ERROR_ALREADY_EXISTS||error==ERROR_FILE_EXISTS)?24:18;
    }
    if(e){DeleteFileW(staged.c_str());if(can_retry(e)&&e!=24)e=18;}
  }
  bool clipping=output_measured&&output_stats.sample>=0.0,over_limit=output_measured&&output_stats.true_peak>target_output;
  std::string warning;if(e==14||e==15)warning="peak measurement failed";else if(!success)warning="output remained above -0.1 dBTP after 6 DSEE passes";
  std::string graph=read_all(graph_log);if(graph.empty())graph="null";fs::path log=write_logs?log_dir/(out.stem().wstring()+L".dsee.json"):fs::path(L"NUL");std::ofstream j(log);
  j<<"{\"pre_gain_sample_peak_dbfs\":"<<number_or_null(pre.ok,pre.sample)<<",\"pre_gain_true_peak_dbfs\":"<<number_or_null(pre.ok,pre.true_peak)<<",\"submitted_input_sample_peak_dbfs\":"<<number_or_null(submitted.ok,submitted.sample)<<",\"submitted_input_true_peak_dbfs\":"<<number_or_null(submitted.ok,submitted.true_peak)<<",\"input_true_peak_dbfs\":"<<number_or_null(submitted.ok,submitted.true_peak)<<",\"applied_gain_db\":"<<applied_gain<<",\"target_input_true_peak_dbfs\":"<<target_input<<",\"target_output_true_peak_dbfs\":"<<target_output<<",\"dsee_passes\":"<<passes<<",\"output_sample_peak_dbfs\":"<<number_or_null(output_measured,output_stats.sample)<<",\"output_true_peak_dbfs\":"<<number_or_null(output_measured,output_stats.true_peak)<<",\"clipping\":"<<(clipping?"true":"false")<<",\"over_limit\":"<<(over_limit?"true":"false")<<",\"warning\":\""<<warning<<"\",\"source\":{\"codec\":\""<<source.codec<<"\",\"profile\":\""<<source.profile<<"\",\"sample_rate\":"<<source.rate<<",\"bit_rate_kbps\":"<<source.bitrate<<",\"bit_rate_method\":\""<<(source.packet_estimate?"audio_packet_payload":source.bitrate?"stream_metadata":"unavailable")<<"\",\"bits_per_sample\":"<<source.bits<<"},\"mapping\":{\"expected_codec\":"<<mapped_codec<<",\"selected_codec\":"<<selected_codec<<",\"format_selection\":\""<<(format_tag<0?"automatic":"manual")<<"\",\"config_mode\":"<<dsee_config_mode<<",\"selected_bitrate_kbps\":"<<selected_bitrate<<",\"vbr\":"<<vbr<<",\"call_set_mode\":false,\"provenance\":\"Automatic mapping: MP3 2, Opus 16, AAC-LC 3, ALAC/FLAC 101; manual selection overrides the mapping\",\"set_mode_value\":null},\"prepared_input\":{\"sample_rate\":"<<rate<<",\"channels\":2,\"requested_bits\":"<<wanted_bits<<",\"used_bits\":"<<used_bits<<",\"bit_depth_fallback\":false},\"output\":{\"sample_rate\":"<<out_rate<<",\"channels\":2,\"container_bits\":"<<(format==1?32:24)<<",\"encoding\":\""<<(format==1?"32-bit float WAV":"signed integer PCM")<<"\"},\"graph\":"<<graph<<",\"success\":"<<(e==0?"true":"false")<<"}\n";
  j.close();
  if(write_logs&&e!=-3&&e!=24){
    for(fs::directory_iterator log_file(log_dir,ec),end;!ec&&log_file!=end;log_file.increment(ec)){
      fs::copy_file(log_file->path(),log_destination/log_file->path().filename(),fs::copy_options::overwrite_existing,ec);
    }
  }
  std::wostringstream summary;summary<<source.rate<<L" Hz/"<<(source.bits?source.bits:16)<<L" bit → "<<out_rate<<L" Hz/"<<(format==1?32:24)<<(format==1?L" bit 浮点":L" bit 整数")<<L"; gain "<<std::fixed<<std::setprecision(1)<<applied_gain<<L" dB; output "<<output_stats.true_peak<<L" dBTP";if(ec)summary<<L"；诊断日志复制失败";last_summary=summary.str();return e;
}

HWND input_edit{},output_edit{},input_browse{},output_browse{},format_combo{},rate_combo{},logs_checkbox{},start_button{},stop_button{},open_button{},main_window{},tag_combo{};
fs::path last_output;fs::path selected_output_dir;fs::path selected_log_dir;std::vector<fs::path> selected_inputs;bool running=false,batch_mode=false,last_output_auto=false;int batch_skipped=0,batch_finished=0;constexpr UINT WM_DSEE_DONE=WM_APP+7;
enum FontRole { Body, Label, Section, Title, FontCount };
struct Placement {
  HWND control;
  int x,y,width,height;
  FontRole font;
  int x_thirds=0, width_thirds=0;
  bool footer=false;
};
std::vector<Placement> placements;
HFONT ui_fonts[FontCount]{};
HBRUSH page_brush{};
UINT ui_dpi=96;
offline_ui::Tone status_tone=offline_ui::Tone::Ready;

void position_controls(){
  RECT area{};
  GetClientRect(main_window,&area);
  const auto s=[](int value){return offline_ui::scale(value,ui_dpi);};
  const int extra_width=area.right-s(offline_ui::width);
  const int extra_height=area.bottom-s(offline_ui::height);
  for(const auto& p:placements){
    SetWindowPos(p.control,nullptr,s(p.x)+MulDiv(extra_width,p.x_thirds,3),s(p.y)+(p.footer?extra_height:0),
      s(p.width)+MulDiv(extra_width,p.width_thirds,3),s(p.height),SWP_NOACTIVATE|SWP_NOZORDER);
  }
  RedrawWindow(main_window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

void layout_controls(UINT dpi){
  ui_dpi=dpi;
  const auto scale=[dpi](int v){return offline_ui::scale(v,dpi);};
  constexpr int sizes[]={15,14,17,26};
  constexpr int weights[]={FW_NORMAL,FW_NORMAL,FW_BOLD,FW_SEMIBOLD};
  HFONT previous[FontCount]{};
  for(int i=0;i<FontCount;++i){
    previous[i]=ui_fonts[i];
    const wchar_t* family=L"Microsoft YaHei UI";
    ui_fonts[i]=CreateFontW(-scale(sizes[i]),0,0,0,weights[i],FALSE,FALSE,FALSE,
      DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,family);
  }
  for(const auto& p:placements)SendMessageW(p.control,WM_SETFONT,reinterpret_cast<WPARAM>(ui_fonts[p.font]),FALSE);
  for(HFONT font:previous)if(font)DeleteObject(font);
  position_controls();
}

void set_tone(offline_ui::Tone tone){
  status_tone=tone;
  RECT status_area{};
  GetClientRect(main_window,&status_area);
  status_area.top=status_area.bottom-offline_ui::scale(offline_ui::footer_height,ui_dpi);
  InvalidateRect(main_window,&status_area,FALSE);
  InvalidateRect(status_label,nullptr,TRUE);
}
void add_choice(HWND combo,const wchar_t*label,int value){
  LRESULT i=SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)label);
  SendMessageW(combo,CB_SETITEMDATA,(WPARAM)i,(LPARAM)value);
}
int choice_value(HWND combo,int fallback){
  LRESULT i=SendMessageW(combo,CB_GETCURSEL,0,0);
  return i==CB_ERR?fallback:(int)SendMessageW(combo,CB_GETITEMDATA,(WPARAM)i,0);
}
constexpr UINT WM_DSEE_PROGRESS=WM_APP+8;
std::wstring error_text(int code){
  switch(code){
    case 10:return L"找不到 ffmpeg.exe。请把项目自编译的 ffmpeg.exe 和 ffprobe.exe 放在程序旁。";
    case 11:return L"无法准备中间 WAV。请检查输出目录权限和可用磁盘空间。";
    case 12:return L"无法读取音频规格。请确认 ffprobe.exe 位于程序旁，且文件未损坏。";
    case 13:return L"暂不支持此编码。当前支持 MP3、Opus、AAC-LC、ALAC 和 FLAC。";
    case 14:return L"输入真峰值测量失败。请查看输出旁的 peak 诊断日志。";
    case 15:return L"DSEE 成品真峰值测量失败。请查看输出旁的 peak 诊断日志。";
    case 16:return L"六次保护性重试后成品仍高于 -0.1 dBTP；已保留日志供检查。";
    case 17:return L"源文件已是 176.4/192 kHz 或更高采样率，按规则跳过 DSEE。";
    case 18:return L"无法写入成品。请检查输出路径、权限、磁盘空间或文件占用。";
    case 19:return L"所选输出采样率不受当前 DSEE 输入采样率支持，或会造成降采样；未输出文件。";
    case 20:return L"此容器的首个音频流不是 Opus。OGG、OGA、OPUS 和 WebM 仅支持 Opus 音频。";
    case 22:return L"找不到 Sony Music Center 的 DSEE 组件。请通过「文件 → Music Center 安装目录」选择安装目录。";
    case 23:return L"输出文件与输入文件相同。请另选输出文件，避免覆盖原音频。";
    case -1:return L"无法启动外部处理程序。请检查程序目录中的运行文件。";
    case -2:return L"外部处理超时，已停止本次转换。";
    default:return L"DSEE 图运行失败（错误码 "+std::to_wstring(code)+L"）。请查看输出旁的 .dsee.json 和诊断日志。";
  }
}
void set_busy(bool busy){
  running=busy;EnableWindow(input_edit,!busy);EnableWindow(output_edit,!busy);
  EnableWindow(input_browse,!busy);EnableWindow(output_browse,!busy);EnableWindow(rate_combo,!busy);EnableWindow(format_combo,!busy);EnableWindow(logs_checkbox,!busy);EnableWindow(start_button,!busy);
  EnableWindow(tag_combo,!busy);
  EnableWindow(stop_button,FALSE);
  ShowWindow(stop_button,busy&&batch_mode?SW_SHOW:SW_HIDE);
  if(busy){EnableWindow(open_button,FALSE);ShowWindow(open_button,SW_HIDE);}
  SetWindowTextW(start_button,busy?L"转换中…":L"开始转换");
  set_tone(busy?offline_ui::Tone::Busy:offline_ui::Tone::Ready);
}
void open_output(){
  if(last_output.empty())return;
  std::wstring arg;
  if(fs::exists(last_output))arg=L"/select,\""+last_output.wstring()+L"\"";
  else arg=L"\""+last_output.parent_path().wstring()+L"\"";
  ShellExecuteW(main_window,L"open",L"explorer.exe",arg.c_str(),nullptr,SW_SHOWNORMAL);
}
bool supported_input(const fs::path& path){
  const auto ext=input_extension(path);
  return ext==L".mp3"||ext==L".aac"||ext==L".m4a"||ext==L".alac"||ext==L".flac"||opus_extension(ext);
}
void show_selection(){if(selected_inputs.empty())SetWindowTextW(input_edit,L"");else if(selected_inputs.size()==1)SetWindowTextW(input_edit,selected_inputs.front().c_str());else{std::wstring s=L"已选择 "+std::to_wstring(selected_inputs.size())+L" 个音频文件（批处理）";SetWindowTextW(input_edit,s.c_str());}}
DWORD selected_rate_hz(){LRESULT i=SendMessageW(rate_combo,CB_GETCURSEL,0,0);return i==CB_ERR?0:(DWORD)SendMessageW(rate_combo,CB_GETITEMDATA,(WPARAM)i,0);}
void refresh_rate_options(const std::vector<fs::path>&inputs){
  DWORD previous=selected_rate_hz();
  constexpr DWORD candidates[]={88200,96000,176400,192000,352800,384000};
  std::vector<DWORD> common;
  bool have_processable=false,probe_ok=true;
  for(size_t i=0;i<inputs.size();++i){
    DWORD source=probe_rate_only(inputs[i],i);
    if(!source){probe_ok=false;break;}
    if(source>=176400)continue;
    DWORD prepared=prepared_rate(source);
    if(!have_processable){for(DWORD candidate:candidates)if(supported_output_rate(prepared,candidate))common.push_back(candidate);have_processable=true;}
    else common.erase(std::remove_if(common.begin(),common.end(),[&](DWORD candidate){return !supported_output_rate(prepared,candidate);}),common.end());
  }
  if(!probe_ok||!have_processable)common.clear();
  SendMessageW(rate_combo,CB_RESETCONTENT,0,0);
  LRESULT automatic=SendMessageW(rate_combo,CB_ADDSTRING,0,(LPARAM)L"自动（2倍，默认）");SendMessageW(rate_combo,CB_SETITEMDATA,(WPARAM)automatic,0);
  LRESULT auto_index=automatic;
  for(DWORD hz:common){
    std::wstring label=std::to_wstring(hz/1000)+L" kHz";
    if(hz%1000)label.insert(label.end()-3,L'.');
    if(hz==88200)label=L"88.2 kHz";else if(hz==96000)label=L"96 kHz";else if(hz==176400)label=L"176.4 kHz";else if(hz==192000)label=L"192 kHz";else if(hz==352800)label=L"352.8 kHz";else if(hz==384000)label=L"384 kHz";
    LRESULT index=SendMessageW(rate_combo,CB_ADDSTRING,0,(LPARAM)label.c_str());SendMessageW(rate_combo,CB_SETITEMDATA,(WPARAM)index,hz);
  }
  LRESULT select=auto_index;
  if(previous)for(LRESULT i=1;i<SendMessageW(rate_combo,CB_GETCOUNT,0,0);++i)if((DWORD)SendMessageW(rate_combo,CB_GETITEMDATA,(WPARAM)i,0)==previous){select=i;break;}
  SendMessageW(rate_combo,CB_SETCURSEL,(WPARAM)select,0);selected_output_rate=(int)SendMessageW(rate_combo,CB_GETITEMDATA,(WPARAM)select,0);
}
void browse_input(){auto p=pick(false);if(!p.empty()){selected_inputs={p};selected_output_dir.clear();selected_log_dir.clear();show_selection();refresh_rate_options(selected_inputs);}}
void browse_output(){auto p=pick(true);if(!p.empty()){last_output_auto=false;SetWindowTextW(output_edit,p.c_str());}}
const wchar_t* format_extension(int format){return format==0?L".flac":format==2?L".m4a":L".wav";}
void update_output_extension(){wchar_t b[4096]{};GetWindowTextW(output_edit,b,4096);if(!b[0])return;fs::path p=b;bool was_last=!last_output.empty()&&p==last_output;p.replace_extension(format_extension(selected_format));SetWindowTextW(output_edit,p.c_str());if(was_last)last_output=p;}
fs::path default_output(const fs::path&in,const fs::path&root,int format){return root/(in.stem().wstring()+L"-dsee"+format_extension(format));}
void start_job(){
  if(running)return;cancel_requested.store(false);std::vector<fs::path> inputs=selected_inputs;wchar_t ib[4096]{},ob[4096]{};GetWindowTextW(input_edit,ib,4096);GetWindowTextW(output_edit,ob,4096);
  if(inputs.empty()){fs::path in=ib;if(fs::is_regular_file(in)&&supported_input(in))inputs.push_back(in);}
  if(inputs.empty()){SetWindowTextW(status_label,L"错误：请选择 MP3、Opus、AAC-LC、ALAC 或 FLAC 文件。");return;}
  refresh_rate_options(inputs);selected_output_rate=(int)selected_rate_hz();selected_output_bits=24;selected_write_logs=SendMessageW(logs_checkbox,BM_GETCHECK,0,0)==BST_CHECKED;
  if(selected_output_rate){DWORD requested=(DWORD)selected_output_rate;for(size_t i=0;i<inputs.size();i++){DWORD source=probe_rate_only(inputs[i],i);if(!source){SetWindowTextW(status_label,(L"错误：无法读取采样率："+inputs[i].filename().wstring()).c_str());return;}if(source>=176400)continue;DWORD prepared=prepared_rate(source);if(!supported_output_rate(prepared,requested)){SetWindowTextW(status_label,(L"所选 "+std::to_wstring(requested)+L" Hz 不适用于输入 "+std::to_wstring(source)+L" Hz："+inputs[i].filename().wstring()+L"。请改选自动（2倍）或与所有输入兼容的频率。").c_str());return;}}}
  fs::path specified=ob;bool batch=inputs.size()>1||!selected_output_dir.empty();batch_mode=batch;if(batch&&!specified.empty())SetWindowTextW(output_edit,L"");
  fs::path default_root=appdir()/L"DSEE";fs::path default_logs=appdir()/L"DSEE-logs";fs::path batch_root=selected_output_dir.empty()?default_root:selected_output_dir;fs::path batch_logs=selected_log_dir.empty()?default_logs:selected_log_dir;int format=(int)SendMessageW(format_combo,CB_GETCURSEL,0,0);if(format<0)format=selected_format;selected_format=format;
  if(!selected_write_logs)batch_logs=fs::temp_directory_path()/L"DSEE-Capture";
  const int format_tag=choice_value(tag_combo,-1);
  const int rate_choice=selected_output_rate, bits=selected_output_bits;const bool write_logs=selected_write_logs;
  if(!batch){fs::path out=specified.empty()?default_output(inputs.front(),default_root,format):specified;last_output=out;last_output_auto=specified.empty();if(specified.empty())SetWindowTextW(output_edit,out.c_str());set_busy(true);SetWindowTextW(status_label,L"正在准备 PCM、测量真峰值并运行 DSEE；较长曲目需要几分钟…");std::thread([in=inputs.front(),out,format,logs=batch_logs,format_tag,rate_choice,bits,write_logs](){int e=convert(in,out,0,format,logs,rate_choice,bits,write_logs,format_tag);PostMessageW(main_window,WM_DSEE_DONE,(WPARAM)e,0);}).detach();return;}
  selected_inputs=inputs;last_output.clear();batch_skipped=0;batch_finished=0;set_busy(true);EnableWindow(stop_button,TRUE);SetWindowTextW(status_label,(L"正在批处理 "+std::to_wstring(inputs.size())+L" 个文件；音频输出到 "+batch_root.wstring()+L"，文档输出到 "+batch_logs.wstring()+L"…").c_str());
  if(!selected_write_logs){SetWindowTextW(status_label,L"批处理准备开始；日志输出已关闭，不会保留文档日志。");batch_logs=fs::temp_directory_path()/L"DSEE-Capture";}
  std::thread([inputs,batch_root,batch_logs,format,format_tag,rate_choice,bits,write_logs](){
    int failures=0,done=0;
    for(const auto&in:inputs){
      if(cancel_requested.load())break;
      fs::path out=default_output(in,batch_root,format);
      std::error_code ec;
      if(fs::exists(out,ec)){batch_skipped++;continue;}
      int e=convert(in,out,0,format,batch_logs,rate_choice,bits,write_logs,format_tag,false);
      if(e==17||e==24)batch_skipped++;
      else if(!e){last_output=out;done++;}
      else if(e==-3)break;
      else failures++;
    }
    batch_finished=done;
    PostMessageW(main_window,WM_DSEE_DONE,(WPARAM)failures,(LPARAM)inputs.size());
  }).detach();
}
void choose_music_center(HWND owner){
  Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
  HRESULT result=CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog));
  if(SUCCEEDED(result)){
    result=dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"选择包含 Sony.Earth 的 Music Center 安装目录");
  }
  if(SUCCEEDED(result))result=dialog->Show(owner);
  if(result==HRESULT_FROM_WIN32(ERROR_CANCELLED))return;
  Microsoft::WRL::ComPtr<IShellItem> selected;
  PWSTR path=nullptr;
  if(SUCCEEDED(result))result=dialog->GetResult(&selected);
  if(SUCCEEDED(result))result=selected->GetDisplayName(SIGDN_FILESYSPATH,&path);
  if(FAILED(result)){
    MessageBoxW(owner,L"无法选择 Music Center 安装目录。",L"DSEE HX",MB_OK|MB_ICONWARNING);
    return;
  }
  const fs::path directory(path);
  CoTaskMemFree(path);
  if(music_center_manifest_at(directory).empty()){
    MessageBoxW(owner,L"请选中包含 Sony.Earth 文件夹及 DSEE HX 组件的 Music Center 安装目录。",L"DSEE HX",MB_OK|MB_ICONWARNING);
    return;
  }
  const auto& value=directory.native();
  const auto bytes=static_cast<DWORD>((value.size()+1)*sizeof(wchar_t));
  if(RegSetKeyValueW(HKEY_CURRENT_USER,music_center_settings,music_center_setting,REG_SZ,value.c_str(),bytes)!=ERROR_SUCCESS){
    MessageBoxW(owner,L"无法保存 Music Center 安装目录。",L"DSEE HX",MB_OK|MB_ICONWARNING);
    return;
  }
  SetWindowTextW(status_label,L"已保存 Music Center 安装目录。");
}

LRESULT CALLBACK wnd(HWND h,UINT m,WPARAM w,LPARAM l){
  if(m==WM_ERASEBKGND)return 1;
  if(m==DM_GETDEFID)return running?0:MAKELRESULT(3,DC_HASDEFID);
  if(m==WM_PAINT){offline_ui::paint(h,ui_dpi,status_tone);return 0;}
  if(m==WM_GETMINMAXINFO){
    const UINT dpi=GetDpiForWindow(h);
    RECT frame{0,0,offline_ui::scale(offline_ui::width,dpi),offline_ui::scale(offline_ui::height,dpi)};
    AdjustWindowRectExForDpi(&frame,static_cast<DWORD>(GetWindowLongPtrW(h,GWL_STYLE)),GetMenu(h)!=nullptr,0,dpi);
    reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize={frame.right-frame.left,frame.bottom-frame.top};
    return 0;
  }
  if(m==WM_SIZE&&w!=SIZE_MINIMIZED&&!placements.empty()){position_controls();return 0;}
  if(m==WM_DPICHANGED&&main_window){
    const RECT& r=*reinterpret_cast<const RECT*>(l);
    SetWindowPos(h,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
    layout_controls(LOWORD(w));
    return 0;
  }
  if(m==WM_DRAWITEM){
    const auto& item=*reinterpret_cast<const DRAWITEMSTRUCT*>(l);
    if(item.CtlType==ODT_BUTTON){offline_ui::draw_button(item,ui_dpi);return TRUE;}
  }
  if(m==WM_CTLCOLORSTATIC||m==WM_CTLCOLORBTN||m==WM_CTLCOLOREDIT){
    const auto dc=reinterpret_cast<HDC>(w);
    const auto control=reinterpret_cast<HWND>(l);
    SetBkMode(dc,TRANSPARENT);
    COLORREF color=offline_ui::ink;
    if(control==status_label)color=offline_ui::status_color(status_tone);
    SetTextColor(dc,color);
    if(control==logs_checkbox&&page_brush){
      SetBkColor(dc,offline_ui::background);
      return reinterpret_cast<LRESULT>(page_brush);
    }
    if(control==input_edit||control==output_edit||control==status_label){
      SetBkColor(dc,offline_ui::surface);
      return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
    }
    return reinterpret_cast<LRESULT>(GetStockObject(HOLLOW_BRUSH));
  }
  if(m==WM_INITMENUPOPUP){
    for(UINT command:{1u,1014u,1015u})EnableMenuItem(reinterpret_cast<HMENU>(w),command,MF_BYCOMMAND|(running?MF_GRAYED:MF_ENABLED));
    return 0;
  }
  if(m==WM_COMMAND){
    const UINT command=LOWORD(w);
    if(HIWORD(w)==CBN_SELCHANGE){
      if(command==5){selected_format=(int)SendMessageW(format_combo,CB_GETCURSEL,0,0);update_output_extension();}
      if(command==7)selected_output_rate=(int)selected_rate_hz();
    }
    switch(command){
    case 1: if(!running)browse_input(); break;
    case 2: browse_output(); break;
    case 3: start_job(); break;
    case 4: open_output(); break;
    case 6:
      if(running){
        cancel_requested.store(true);
        EnableWindow(stop_button,FALSE);
        SetWindowTextW(status_label,L"正在终止当前处理并删除未完成文件，请稍候…");
      }
      break;
    case 1010: {
      const fs::path folder=appdir()/L"DSEE";
      std::error_code error;
      fs::create_directories(folder,error);
      if(error||reinterpret_cast<INT_PTR>(ShellExecuteW(h,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32){
        MessageBoxW(h,L"无法打开默认输出文件夹。请检查程序目录权限。",L"DSEE HX",MB_OK|MB_ICONWARNING);
      }
      break;
    }
    case 1011:
      MessageBoxW(h,
        L"1. 将 MP3、AAC-LC、ALAC、FLAC、Opus 音频或文件夹拖入窗口，也可以点「选择音频」。\n\n"
        L"2. 选择 FLAC、WAV 或 ALAC。采样率和 DSEE 格式标签可以使用默认的自动选项。\n\n"
        L"3. 点「开始转换」。输出路径留空时，成品保存到程序旁的 DSEE 文件夹。转换完成后可点「打开输出位置」。\n\n"
        L"一次拖入多个音频或一个文件夹即可批量转换。批量转换可以中途终止。",
        L"使用说明",MB_OK|MB_ICONINFORMATION);
      break;
    case 1012:
      if(reinterpret_cast<INT_PTR>(ShellExecuteW(h,L"open",L"https://github.com/TiercelX/DSEE-HX-Offline-Upsampler",nullptr,nullptr,SW_SHOWNORMAL))<=32){
        MessageBoxW(h,L"无法打开浏览器。项目地址为 https://github.com/TiercelX/DSEE-HX-Offline-Upsampler",L"GitHub 项目",MB_OK|MB_ICONWARNING);
      }
      break;
    case 1013:
      MessageBoxW(h,L"DSEE HX 离线音频升频\n\n通过本机的 Sony Music Center DSEE HX 滤镜处理音频，输出 FLAC、WAV 或 ALAC。",
        L"关于 DSEE HX 离线升频",MB_OK|MB_ICONINFORMATION);
      break;
    case 1014: if(!running)choose_music_center(h); break;
    case 1015:
      if(!running){
        const LSTATUS result=RegDeleteKeyValueW(HKEY_CURRENT_USER,music_center_settings,music_center_setting);
        if(result==ERROR_SUCCESS||result==ERROR_FILE_NOT_FOUND)SetWindowTextW(status_label,L"已恢复自动查找 Music Center。");
        else MessageBoxW(h,L"无法恢复自动查找。",L"DSEE HX",MB_OK|MB_ICONWARNING);
      }
      break;
    }
    return 0;
  }
  if(m==WM_DROPFILES){HDROP d=(HDROP)w;if(!running){selected_inputs.clear();selected_output_dir.clear();selected_log_dir.clear();UINT count=DragQueryFileW(d,0xffffffff,nullptr,0);fs::path dropped_folder;for(UINT i=0;i<count;i++){wchar_t p[4096]{};DragQueryFileW(d,i,p,4096);fs::path dropped=p;if(fs::is_directory(dropped)){if(count==1)dropped_folder=dropped;for(const auto&entry:fs::directory_iterator(dropped))if(entry.is_regular_file()&&supported_input(entry.path()))selected_inputs.push_back(entry.path());}else if(fs::is_regular_file(dropped)&&supported_input(dropped))selected_inputs.push_back(dropped);}std::sort(selected_inputs.begin(),selected_inputs.end());selected_inputs.erase(std::unique(selected_inputs.begin(),selected_inputs.end()),selected_inputs.end());if(!dropped_folder.empty()){selected_output_dir=appdir()/L"DSEE"/dropped_folder.filename();selected_log_dir=appdir()/L"DSEE-logs"/dropped_folder.filename();}show_selection();refresh_rate_options(selected_inputs);if(selected_inputs.size()>1)SetWindowTextW(output_edit,L"");else if(selected_inputs.size()==1){wchar_t b[4096]{};GetWindowTextW(output_edit,b,4096);if(last_output_auto&&!last_output.empty()&&fs::path(b)==last_output)SetWindowTextW(output_edit,L"");}}DragFinish(d);return 0;}
  if(m==WM_DSEE_PROGRESS){auto p=(std::wstring*)l;if(p){SetWindowTextW(status_label,p->c_str());delete p;}return 0;}
  if(m==WM_DSEE_DONE){
    const int code=static_cast<int>(w),count=static_cast<int>(l);
    set_busy(false);
    std::wstring message;
    if(batch_mode){
      EnableWindow(open_button,!last_output.empty());
      if(cancel_requested.load()){
        message=L"批处理已终止：已完成 "+std::to_wstring(batch_finished)+L" 个，跳过 "+std::to_wstring(batch_skipped)+L" 个，剩余未处理文件未启动。";
        set_tone(offline_ui::Tone::Warning);
      }else{
        message=L"批处理完成：共 "+std::to_wstring(count)+L" 个，跳过 "+std::to_wstring(batch_skipped)+L" 个"
          +(code?L"，失败 "+std::to_wstring(code)+L" 个。":L"。");
        set_tone(code?offline_ui::Tone::Warning:offline_ui::Tone::Success);
      }
      cancel_requested.store(false);
      batch_mode=false;
    }else if(code==0){
      EnableWindow(open_button,TRUE);
      message=L"完成："+last_summary;
      set_tone(offline_ui::Tone::Success);
    }else{
      EnableWindow(open_button,FALSE);
      message=(code==17?L"已跳过：":L"失败：")+error_text(code);
      set_tone(offline_ui::Tone::Warning);
    }
    ShowWindow(open_button,IsWindowEnabled(open_button)?SW_SHOW:SW_HIDE);
    SetWindowTextW(status_label,message.c_str());
    return 0;
  }
  if(m==WM_CLOSE&&running){MessageBoxW(h,L"转换仍在进行。完成后即可关闭窗口。",L"离线 DSEE",MB_OK|MB_ICONINFORMATION);return 0;}
  if(m==WM_DESTROY){for(HFONT font:ui_fonts)if(font)DeleteObject(font);PostQuitMessage(0);return 0;}return DefWindowProcW(h,m,w,l);
}
int WINAPI wWinMain(HINSTANCE hi,HINSTANCE,LPWSTR,int){
  int n=0;LPWSTR* a=CommandLineToArgvW(GetCommandLineW(),&n);CoInitializeEx(0,COINIT_APARTMENTTHREADED);
  if(n>=3){
    selected_write_logs=true;int sec=0;int format_tag=-1;
    for(int i=3;i<n;i++){
      std::wstring option=a[i];if(i+1>=n){LocalFree(a);CoUninitialize();return 21;}
      std::wstring value=a[++i];
      if(option==L"--seconds"){sec=_wtoi(value.c_str());if(sec<0){LocalFree(a);CoUninitialize();return 21;}}
      else if(option==L"--format-tag"){
        if(value==L"auto")format_tag=-1;
        else if(value==L"2"||value==L"3"||value==L"4"||value==L"16"||value==L"101")format_tag=_wtoi(value.c_str());
        else{LocalFree(a);CoUninitialize();return 21;}
      }else{LocalFree(a);CoUninitialize();return 21;}
    }
    const auto extension=input_extension(fs::path(a[2]));
    const int format=extension==L".flac"?0:extension==L".m4a"||extension==L".alac"?2:1;
    int e=convert(a[1],a[2],sec,format,fs::path(),selected_output_rate,selected_output_bits,true,format_tag);LocalFree(a);CoUninitialize();return e;
  }if(a)LocalFree(a);
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  ULONG_PTR graphics_token=0;
  Gdiplus::GdiplusStartupInput graphics_options;
  if(Gdiplus::GdiplusStartup(&graphics_token,&graphics_options,nullptr)!=Gdiplus::Ok){CoUninitialize();return 1;}

  WNDCLASSW c{};
  c.hInstance=hi;c.lpfnWndProc=wnd;c.lpszClassName=L"DseeOfflineGui";
  c.hCursor=LoadCursorW(nullptr,IDC_ARROW);
  c.hIcon=LoadIconW(hi,MAKEINTRESOURCEW(101));
  page_brush=CreateSolidBrush(offline_ui::background);
  RegisterClassW(&c);
  constexpr DWORD window_style=WS_OVERLAPPEDWINDOW;
  const UINT dpi=GetDpiForSystem();
  RECT frame{0,0,offline_ui::scale(offline_ui::width,dpi),offline_ui::scale(offline_ui::height,dpi)};
  const HMENU menu=LoadMenuW(hi,MAKEINTRESOURCEW(102));
  AdjustWindowRectExForDpi(&frame,window_style,menu!=nullptr,0,dpi);
  RECT work_area{};
  SystemParametersInfoW(SPI_GETWORKAREA,0,&work_area,0);
  const int width=frame.right-frame.left,height=frame.bottom-frame.top;
  main_window=CreateWindowW(c.lpszClassName,L"DSEE HX 离线升频",window_style,
    work_area.left+std::max(0L,(work_area.right-work_area.left-width)/2),
    work_area.top+std::max(0L,(work_area.bottom-work_area.top-height)/2),
    width,height,nullptr,menu,hi,nullptr);
  if(!main_window){
    if(menu)DestroyMenu(menu);
    UnregisterClassW(c.lpszClassName,hi);
    if(page_brush)DeleteObject(page_brush);
    Gdiplus::GdiplusShutdown(graphics_token);CoUninitialize();return 1;
  }
  DragAcceptFiles(main_window,TRUE);

  auto control=[&](const wchar_t* cls,const wchar_t* content,DWORD style,int x,int y,int w,int h,FontRole font,
                   int id=0,int x_thirds=0,int width_thirds=0,bool footer=false){
    HWND handle=CreateWindowW(cls,content,WS_CHILD|WS_VISIBLE|style,0,0,0,0,main_window,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),hi,nullptr);
    placements.push_back({handle,x,y,w,h,font,x_thirds,width_thirds,footer});
    return handle;
  };
  auto label=[&](const wchar_t* content,int x,int y,int w,int h,FontRole font,int column=0){
    return control(L"STATIC",content,SS_NOPREFIX,x,y,w,h,font,0,column,0);
  };
  auto button=[&](const wchar_t* content,int id,int x,int y,int w,int h,bool enabled=true,bool footer=false){
    return control(L"BUTTON",content,BS_OWNERDRAW|WS_TABSTOP|(enabled?0:WS_DISABLED),x,y,w,h,Body,id,3,0,footer);
  };
  auto combo=[&](int id,int x,int column){
    return control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP|WS_VSCROLL,x,267,196,184,Body,id,column,1);
  };

  label(L"离线音频升频",24,17,400,39,Title);
  label(L"拖入音频文件或文件夹",90,84,420,26,Section);
  input_edit=control(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,99,125,420,23,Body,0,0,3);
  SendMessageW(input_edit,EM_SETCUEBANNER,FALSE,reinterpret_cast<LPARAM>(L"MP3、AAC-LC、ALAC、FLAC、Opus / WebM"));
  input_browse=button(L"选择音频…",1,546,116,116,38);

  label(L"输出设置",24,193,300,26,Section);
  label(L"文件格式",42,241,196,21,Label);
  format_combo=combo(5,42,0);
  add_choice(format_combo,L"FLAC  ·  24 位",0);
  add_choice(format_combo,L"WAV  ·  32 位浮点",1);
  add_choice(format_combo,L"ALAC  ·  24 位",2);
  SendMessageW(format_combo,CB_SETCURSEL,0,0);

  label(L"输出采样率",252,241,196,21,Label,1);
  rate_combo=combo(7,252,1);
  add_choice(rate_combo,L"自动（2 倍）",0);
  SendMessageW(rate_combo,CB_SETCURSEL,0,0);

  label(L"DSEE 格式标签",462,241,196,21,Label,2);
  tag_combo=combo(10,462,2);
  add_choice(tag_combo,L"按源文件自动选择",-1);
  add_choice(tag_combo,L"AAC-LC",3);
  add_choice(tag_combo,L"MP3",2);
  add_choice(tag_combo,L"WMA",4);
  add_choice(tag_combo,L"PCM（WAV）",16);
  add_choice(tag_combo,L"无损（ALAC / FLAC）",101);
  SendMessageW(tag_combo,CB_SETCURSEL,0,0);

  output_edit=control(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,51,315,466,23,Body,0,0,3);
  SendMessageW(output_edit,EM_SETCUEBANNER,FALSE,reinterpret_cast<LPARAM>(L"默认保存到 DSEE 文件夹"));
  output_browse=button(L"保存位置…",2,544,307,118,36);

  logs_checkbox=control(L"BUTTON",L"保留处理日志",BS_AUTOCHECKBOX|WS_TABSTOP,24,367,150,28,Body,9);
  status_label=control(L"STATIC",L"待命。",SS_NOPREFIX,42,422,395,44,Body,0,0,3,true);
  open_button=button(L"打开输出位置",4,452,422,112,36,false,true);
  stop_button=button(L"终止批处理",6,452,422,112,36,false,true);
  start_button=button(L"开始转换",3,576,422,104,36,true,true);
  ShowWindow(open_button,SW_HIDE);
  ShowWindow(stop_button,SW_HIDE);

  layout_controls(GetDpiForWindow(main_window));
  ShowWindow(main_window,SW_SHOW);
  UpdateWindow(main_window);
  MSG m{};
  while(GetMessageW(&m,nullptr,0,0)>0){
    if(!IsDialogMessageW(main_window,&m)){TranslateMessage(&m);DispatchMessageW(&m);}
  }
  UnregisterClassW(c.lpszClassName,hi);
  if(page_brush)DeleteObject(page_brush);
  Gdiplus::GdiplusShutdown(graphics_token);
  CoUninitialize();
  return 0;
}
