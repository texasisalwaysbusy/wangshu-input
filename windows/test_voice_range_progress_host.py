#!/usr/bin/env python3
"""Exercise exact voice-position read using fault-injected TSF-like ranges, not Windows TSF."""
from pathlib import Path
import argparse,hashlib,os,subprocess,sys
header=Path(__file__).resolve().parent/'voice_position.h'
header_bytes=header.read_bytes()
source=header_bytes.decode('utf-8-sig').replace('\r\n','\n')
def extract(prefix):
 if source.count(prefix)!=1:raise RuntimeError('expected one production definition: '+prefix)
 start=source.index(prefix);brace=source.index('{',start);depth=0
 for end in range(brace,len(source)):
  if source[end]=='{':depth+=1
  elif source[end]=='}':
   depth-=1
   if depth==0:return source[start:end+1]
 raise RuntimeError('method not found')
# Only the fake TSF types below are local to this probe. Extract the same
# template definitions used by both the guarded path and the public wrapper.
clone=extract('inline HRESULT clone(')
validate=extract('inline bool textValid(')
gate=extract('template<class Allowed>\ninline bool rangeAllowed(')
checked=extract('template<class Allowed>\ninline HRESULT readChecked(')
read=extract('inline HRESULT read(')
production='\n'.join((clone,validate,gate,checked,read))
body=r'''
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <initializer_list>
using HRESULT=int32_t;using LONG=int32_t;using ULONG=uint32_t;using WCHAR=wchar_t;using TfEditCookie=int;
constexpr HRESULT S_OK=0,S_FALSE=1,E_FAIL=-1,E_ABORT=-2;constexpr int TF_ANCHOR_START=0,TF_ANCHOR_END=1,TF_TF_MOVESTART=1;
#define FAILED(x) ((x)<0)
struct ITfRange{virtual ~ITfRange()=default;virtual HRESULT Clone(ITfRange**)=0;virtual unsigned Release()=0;virtual HRESULT CompareStart(TfEditCookie,ITfRange*,int,LONG*)=0;virtual HRESULT GetText(TfEditCookie,int,WCHAR*,ULONG,ULONG*)=0;virtual HRESULT ShiftStart(TfEditCookie,LONG,LONG*,const void*)=0;};
struct Transfers{
 size_t reads=0;
 ITfRange* approved=nullptr;
 bool mismatch=false;
};
struct FakeRange:ITfRange{
 std::shared_ptr<Transfers> transfers=std::make_shared<Transfers>();
 std::shared_ptr<std::wstring> text;size_t start=0,end=0;int advance=1;bool partial=false,zero=false;
 FakeRange(std::shared_ptr<std::wstring> x,int step=1,bool sfalse=false):text(x),end(x->size()),advance(step),partial(sfalse){}
 HRESULT Clone(ITfRange** out)override{*out=new FakeRange(*this);return S_OK;}
 unsigned Release()override{delete this;return 0;}
 HRESULT CompareStart(TfEditCookie,ITfRange* other,int anchor,LONG* order)override{auto* r=static_cast<FakeRange*>(other);auto b=anchor==TF_ANCHOR_END?r->end:r->start;*order=start<b?-1:start>b?1:0;return S_OK;}
 HRESULT ShiftStart(TfEditCookie,LONG count,LONG* shifted,const void*)override{auto old=start;start=std::min(end,start+static_cast<size_t>(count));*shifted=static_cast<LONG>(start-old);return S_OK;}
 HRESULT GetText(TfEditCookie,int,WCHAR* out,ULONG,ULONG* n)override{
  ++transfers->reads;
  if(transfers->approved&&transfers->approved!=this)transfers->mismatch=true;
  transfers->approved=nullptr;
  if(start>=end){*n=0;return S_FALSE;}
  out[0]=(*text)[start];*n=zero?0:1;start=std::min(end,start+advance);return partial?S_FALSE:S_OK;
 }
};
namespace wangshu::voice_position{
constexpr size_t MaxUnits=32768;
struct ReleaseRange{void operator()(ITfRange*p)const{if(p)p->Release();}};using Range=std::unique_ptr<ITfRange,ReleaseRange>;
''' + production + r'''

}
static unsigned pass=0,fail=0;
static void test(bool yes,const char* label){if(yes){++pass;std::cout<<"PASS "<<label<<"\n";}else{++fail;std::cout<<"FAIL "<<label<<"\n";}}
static HRESULT run(const std::wstring& value,std::wstring& out,int step=1,bool partial=false,bool zero=false){auto text=std::make_shared<std::wstring>(value);FakeRange r(text,step,partial);r.zero=zero;return wangshu::voice_position::read(0,&r,out);}
int main(){std::wstring a,b;
 test(run(L"ABCDEF",a)==S_OK&&a==L"ABCDEF","normal partial chunk covers all characters");
 test(run(L"ABCDEF",a,1,true)==S_OK&&a==L"ABCDEF","S_FALSE with positive partial text remains readable");
 test(run(std::wstring{wchar_t(0xd83d),wchar_t(0xde00),L'e',wchar_t(0x301)},a)==S_OK&&a.size()==4,"split surrogate pair and combining mark survive full read in synthetic WCHAR model");
 test(FAILED(run(L"ABCDEF",a,0)),"nonadvancing host is rejected");
 test(FAILED(run(L"ABCDEF",a,1,false,true)),"zero returned characters are rejected");
 HRESULT x=run(L"ABCDEF",a,2),y=run(L"AZCDEF",b,2);std::cout<<"OBS faulty overadvance statuses="<<x<<","<<y<<" same_snapshot="<<(a==b)<<"\n";
 test(FAILED(x)&&FAILED(y),"faulty host skipping returned characters is rejected");
 // Every clone shares transfer counters. Checking only the returned status
 // would miss hosts that were already asked for a denied chunk.
 for(unsigned limit:{0u,1u,4u}){
  FakeRange source(std::make_shared<std::wstring>(L"ABCD"),1,true);
  const auto& transfers=*source.transfers;
  size_t checks=0;bool valid=true;
  std::wstring result;
  auto status=wangshu::voice_position::readChecked(0,&source,result,false,[&](ITfRange* span){
   const auto index=checks++;
   auto* cursor=static_cast<FakeRange*>(span);
   if(!cursor||cursor==&source||cursor->start!=index||cursor->end!=4||
      cursor->transfers!=source.transfers||transfers.reads!=index){valid=false;return false;}
   if(index>=limit)return false;
   source.transfers->approved=span;
   return true;
  });
  const bool complete=limit==4;
  const bool exact=valid&&!transfers.mismatch&&!transfers.approved&&transfers.reads==limit&&
                   checks==(complete?limit:limit+1)&&source.start==0&&source.end==4;
  if(complete)test(exact&&status==S_OK&&result==L"ABCD","each positive S_FALSE transfer uses its approved remaining span");
  else test(exact&&status==E_ABORT&&result.size()<=limit&&source.text->compare(0,result.size(),result)==0,
            limit?"revocation prevents the next transfer":"initial refusal prevents all transfers");
 }
 {
  FakeRange source(std::make_shared<std::wstring>(L"AB"));
  int checks=0;
  auto hr=wangshu::voice_position::readChecked(0,&source,a,false,[&]{return ++checks==1;});
  test(hr==E_ABORT&&checks==2&&source.transfers->reads==1&&source.start==0,"a lifetime-only guard can revoke mid-read");
 }
 {
  FakeRange source(std::make_shared<std::wstring>(L"AB"));
  int spans=0,fallbacks=0;
  auto hr=wangshu::voice_position::readChecked(0,&source,a,false,[&](ITfRange* span=nullptr){
   if(span){++spans;return false;}
   ++fallbacks;return true;
  });
  test(hr==E_ABORT&&spans==1&&!fallbacks&&!source.transfers->reads,"span refusal wins over a permissive no-argument fallback");
 }
 {
  FakeRange source(std::make_shared<std::wstring>(std::wstring{L'A',wchar_t(0xd83d)}));
  test(wangshu::voice_position::read(0,&source,a)==E_FAIL&&
       wangshu::voice_position::read(0,&source,b,true)==S_OK&&b==*source.text,
       "a trailing high surrogate is allowed only for an explicit split prefix");
 }
 std::cout<<"RESULT passed="<<pass<<" failed="<<fail<<"; extracted production readChecked/read; fake range, real TSF NOT_RUN\n";return fail?1:0;}
'''
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--emit-cpp',type=Path,help='only write a new absolute .cpp path; leave compilation and execution to the host runner')
args=parser.parse_args()
payload=body.encode('utf-8')
def identities():
 for key,data in [('HEADER',header_bytes),('READ',read.encode()),('READ_CHECKED',checked.encode()),
                  ('RANGE_ALLOWED',gate.encode()),('CPP',payload)]:
  print(key+'_SHA256',hashlib.sha256(data).hexdigest())

if args.emit_cpp is not None:
 output=args.emit_cpp
 if not output.is_absolute() or output.suffix.lower()!='.cpp':
  parser.error('--emit-cpp needs an absolute .cpp file name')
 if os.name=='nt' and (output.drive.upper()!='E:' or output.is_reserved() or ':' in str(output)[2:]):
  parser.error('Windows output must be a regular E-drive path')
 if output.parent.resolve(strict=True)!=output.parent:
  parser.error('choose an existing, unredirected output directory')
 with output.open('xb') as stream:
  stream.write(payload)
 identities()
 print('TEST_STATUS NOT_RUN (source only)')
 raise SystemExit(0)
if not sys.platform.startswith('linux'):
 parser.error('use --emit-cpp for the native host runner; in-memory execution requires Linux')
fd=os.memfd_create('voice-range-progress-test',0)
try:
 cmd=['/usr/bin/g++','-std=c++17','-Os','-pipe','-x','c++','-','-o',f'/proc/self/fd/{fd}'];p=subprocess.run(cmd,input=payload,stdout=subprocess.PIPE,stderr=subprocess.PIPE,pass_fds=(fd,),timeout=60)
 if p.returncode:print(p.stderr.decode(errors='replace'));raise SystemExit(p.returncode)
 rd=os.open(f'/proc/self/fd/{fd}',os.O_RDONLY);os.close(fd);fd=-1
 try:r=subprocess.run([f'/proc/self/fd/{rd}'],stdout=subprocess.PIPE,stderr=subprocess.PIPE,pass_fds=(rd,),timeout=15)
 finally:os.close(rd)
 print(r.stdout.decode(errors='replace'),end='');print(r.stderr.decode(errors='replace'),end='',file=sys.stderr);identities();print('TEST_EXIT',r.returncode);raise SystemExit(r.returncode)
finally:
 if fd>=0:os.close(fd)
