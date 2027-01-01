// license:BSD-3-Clause
// Standalone Windows helper/IPC smoke; no MAME build, ROM, desktop or CAP.
// CMake/MSVC: /std:c++17 /EHsc /W4, WIN32_LEAN_AND_MEAN NOMINMAX,
// link d3d11 dxgi advapi32 ole32. Run separately --optout and --hardware.
#include "native_raster_ipc.h"
#include <d3d11_1.h>
#include <sddl.h>
#include <objbase.h>
#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace native_raster_export;
namespace {
void require(bool ok,char const *what) { if(!ok) throw std::runtime_error(what); }
void hr(HRESULT result,char const *what) { require(SUCCEEDED(result),what); }
struct handle { HANDLE h=nullptr; ~handle(){if(h&&h!=INVALID_HANDLE_VALUE) CloseHandle(h);} };
struct pipe_pair {
	handle server,client;
	pipe_pair()
	{
		handle token;
		require(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token.h)!=FALSE,"token");
		DWORD size=0; GetTokenInformation(token.h,TokenUser,nullptr,0,&size);
		require(size>0 && size<65536,"token size");
		std::vector<unsigned char> data(size);
		require(GetTokenInformation(token.h,TokenUser,data.data(),size,&size)!=FALSE,"token user");
		LPWSTR sid=nullptr;
		require(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid,&sid)!=FALSE,"sid");
		std::wstring sddl=L"D:P(A;;GA;;;"+std::wstring(sid)+L")";
		LocalFree(sid);
		PSECURITY_DESCRIPTOR sd=nullptr;
		require(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&sd,nullptr)!=FALSE,"DACL");
		GUID id{}; wchar_t guid[40]{}; hr(CoCreateGuid(&id),"guid"); require(StringFromGUID2(id,guid,40)>0,"guid string");
		std::wstring name=L"\\\\.\\pipe\\mame-native-raster-fixture-"+std::wstring(guid);
		SECURITY_ATTRIBUTES sa{sizeof(sa),sd,TRUE};
		server.h=CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_FIRST_PIPE_INSTANCE,
			PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,4096,4096,0,&sa);
		LocalFree(sd);
		require(server.h!=INVALID_HANDLE_VALUE,"server");
		client.h=CreateFileW(name.c_str(),GENERIC_READ|FILE_WRITE_ATTRIBUTES,0,nullptr,OPEN_EXISTING,0,nullptr);
		require(client.h!=INVALID_HANDLE_VALUE,"client");
		require(ConnectNamedPipe(server.h,nullptr)!=FALSE||GetLastError()==ERROR_PIPE_CONNECTED,"connect");
		DWORD mode=PIPE_READMODE_MESSAGE|PIPE_NOWAIT;
		require(SetNamedPipeHandleState(client.h,&mode,nullptr,nullptr)!=FALSE,"read mode");
	}
	packet read()
	{
		packet p{}; DWORD n=0;
		auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
		for(;;) {
			if(ReadFile(client.h,&p,sizeof(p),&n,nullptr)) { require(n==sizeof(p),"packet size"); return p; }
			require(GetLastError()==ERROR_NO_DATA && std::chrono::steady_clock::now()<deadline,"packet deadline");
			Sleep(1);
		}
	}
};
template<class T> com<T> own(T *raw) { return com<T>(raw); }
struct device_pair {
	com<ID3D11Device> d,e;
	com<ID3D11DeviceContext> c,f;
	word adapter=0;
	device_pair()
	{
		ID3D11Device *a=nullptr,*b=nullptr;
		ID3D11DeviceContext *x=nullptr,*y=nullptr;
		hr(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
			nullptr,0,D3D11_SDK_VERSION,&a,nullptr,&x),"hardware device");
		d=own(a); c=own(x);
		IDXGIDevice *dx=nullptr; hr(a->QueryInterface(IID_PPV_ARGS(&dx)),"DXGI"); auto dxo=own(dx);
		IDXGIAdapter *ad=nullptr; hr(dx->GetAdapter(&ad),"adapter"); auto ao=own(ad);
		DXGI_ADAPTER_DESC desc{}; hr(ad->GetDesc(&desc),"adapter desc");
		adapter=word(desc.AdapterLuid.LowPart)|(word(std::uint32_t(desc.AdapterLuid.HighPart))<<32);
		hr(D3D11CreateDevice(ad,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
			nullptr,0,D3D11_SDK_VERSION,&b,nullptr,&y),"consumer device");
		e=own(b); f=own(y);
	}
};
com<ID3D11Texture2D> texture(ID3D11Device *d,unsigned w,unsigned h,bool stage=false)
{
	D3D11_TEXTURE2D_DESC td{};
	td.Width=w; td.Height=h; td.MipLevels=td.ArraySize=1; td.SampleDesc.Count=1;
	td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
	td.Usage=stage?D3D11_USAGE_STAGING:D3D11_USAGE_DEFAULT;
	td.CPUAccessFlags=stage?D3D11_CPU_ACCESS_READ:0;
	ID3D11Texture2D *t=nullptr; hr(d->CreateTexture2D(&td,nullptr,&t),"texture");
	return own(t);
}
struct imported {
	com<ID3D11Texture2D> tex;
	com<IDXGIKeyedMutex> mutex;
	imported(ID3D11Device *d,packet const &h,unsigned w,unsigned height,word gen,word adapter)
	{
		require(h.magic==magic && h.version==push_version && h.kind==word(kind::hello) &&
			h.generation==gen && h.status==GetCurrentProcessId() && h.sequence==adapter &&
			h.timestamp==((word(w)<<32)|height) && h.value && h.value<=UINTPTR_MAX,"hello");
		handle copy;
		require(DuplicateHandle(GetCurrentProcess(),reinterpret_cast<HANDLE>(std::uintptr_t(h.value)),
			GetCurrentProcess(),&copy.h,0,FALSE,DUPLICATE_SAME_ACCESS)!=FALSE,"duplicate exact handle");
		ID3D11Device1 *d1=nullptr; hr(d->QueryInterface(IID_PPV_ARGS(&d1)),"device1"); auto dx=own(d1);
		ID3D11Texture2D *t=nullptr; hr(d1->OpenSharedResource1(copy.h,IID_PPV_ARGS(&t)),"open NT"); tex=own(t);
		IDXGIKeyedMutex *m=nullptr; hr(t->QueryInterface(IID_PPV_ARGS(&m)),"keyed mutex"); mutex=own(m);
	}
	void verify(ID3D11Device *d,ID3D11DeviceContext *c,unsigned w,unsigned h,std::uint32_t expected)
	{
		auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
		for(;;) {
			auto r=mutex->AcquireSync(1,0);
			if(r==S_OK) break;
			require(r==WAIT_TIMEOUT && std::chrono::steady_clock::now()<deadline,"consumer acquire");
			Sleep(1);
		}
		auto st=texture(d,w,h,true); c->CopyResource(st.get(),tex.get());
		D3D11_MAPPED_SUBRESOURCE map{}; hr(c->Map(st.get(),0,D3D11_MAP_READ,0,&map),"readback");
		bool exact=true;
		for(unsigned y=0;y<h;++y) for(unsigned x=0;x<w;++x) {
			std::uint32_t actual=0;
			std::memcpy(&actual,static_cast<unsigned char*>(map.pData)+size_t(y)*map.RowPitch+x*4,4);
			exact&=actual==expected;
		}
		c->Unmap(st.get(),0);
		hr(mutex->ReleaseSync(0),"consumer release");
		require(exact,"native pixel compare");
	}
};
void ack(packet const &p,word gen,word seq,word copies,word busy)
{
	require(p.magic==magic && p.version==push_version && p.kind==word(kind::ack) &&
		p.generation==gen && p.sequence==seq && p.timestamp && p.status==copies &&
		p.value==busy && copies+busy==seq,"ack counters");
}
void verify_nowait_full()
{
	pipe_pair pipe;
	DWORD mode=PIPE_NOWAIT|PIPE_READMODE_MESSAGE,state=0;
	require(SetNamedPipeHandleState(pipe.server.h,&mode,nullptr,nullptr)!=FALSE &&
		GetNamedPipeHandleStateW(pipe.server.h,&state,nullptr,nullptr,nullptr,nullptr,0)!=FALSE &&
		(state&PIPE_NOWAIT),"server nonblocking");
	const packet p=make(kind::ack,1,1,1,1,0);
	auto start=std::chrono::steady_clock::now(); bool full=false;
	for(unsigned i=0;i<4096;++i)
	{
		DWORD written=0;
		const BOOL ok=WriteFile(pipe.server.h,&p,sizeof(p),&written,nullptr);
		require(ok!=FALSE,"unexpected full-pipe write error");
		if(written==0) { full=true; break; }
		require(written==sizeof(p),"partial message");
		require(std::chrono::steady_clock::now()-start<std::chrono::seconds(2),"no-reader deadline");
	}
	require(full && std::chrono::steady_clock::now()-start<std::chrono::seconds(2),"full pipe not witnessed");
}
void setenv_word(char const *name,word value)
{
	require(SetEnvironmentVariableA(name,std::to_string(value).c_str())!=FALSE,"set optin");
}
void fill(ID3D11DeviceContext *c,ID3D11Texture2D *t,unsigned w,unsigned h,uint32_t value)
{
	std::vector<uint32_t> pixels(size_t(w)*h,value); c->UpdateSubresource(t,0,nullptr,pixels.data(),w*4,0);
}
} // namespace
int main(int argc,char **argv)
try {
	require(argc==2,"mode");
	const std::string mode=argv[1];
	if(mode=="--optout")
	{
		for(auto name:{"MAME_NATIVE_RASTER_PIPE","MAME_NATIVE_RASTER_ADAPTER","MAME_NATIVE_RASTER_GENERATION"})
			SetEnvironmentVariableA(name,nullptr);
		require(!config().valid(),"default disabled");
		std::cout<<"MAME_NATIVE_RASTER_OPTOUT passed=1\n"; return 0;
	}
	require(mode=="--hardware","mode");
	verify_nowait_full();
	device_pair dev; pipe_pair pipe;
	setenv_word("MAME_NATIVE_RASTER_PIPE",reinterpret_cast<std::uintptr_t>(pipe.server.h));
	setenv_word("MAME_NATIVE_RASTER_ADAPTER",dev.adapter);
	setenv_word("MAME_NATIVE_RASTER_GENERATION",7);
	HANDLE server_value=pipe.server.h;
	producer prod;
	// Transfer server handle ownership to producer after its validated call.
	auto src=texture(dev.d.get(),4,4);
	fill(dev.c.get(),src.get(),4,4,0xff123456);
	prod.frame(dev.d.get(),dev.c.get(),src.get());
	pipe.server.h=nullptr;
	imported first(dev.e.get(),pipe.read(),4,4,7,dev.adapter);
	ack(pipe.read(),7,1,1,0);
	// No reader and no consumer release while key=1. Repeated calls must drop,
	// without modifying pending frame or writing more messages.
	auto begin=std::chrono::steady_clock::now();
	for(unsigned i=0;i<8;++i) { Sleep(1); prod.frame(dev.d.get(),dev.c.get(),src.get()); }
	require(std::chrono::steady_clock::now()-begin<std::chrono::seconds(2),"busy deadline");
	first.verify(dev.e.get(),dev.f.get(),4,4,0xff123456);
	fill(dev.c.get(),src.get(),4,4,0xffa5b6c7);
	Sleep(1); prod.frame(dev.d.get(),dev.c.get(),src.get());
	ack(pipe.read(),7,10,2,8); first.verify(dev.e.get(),dev.f.get(),4,4,0xffa5b6c7);
	auto new_src=texture(dev.d.get(),8,4); fill(dev.c.get(),new_src.get(),8,4,0xff556677);
	Sleep(1); prod.frame(dev.d.get(),dev.c.get(),new_src.get());
	imported second(dev.e.get(),pipe.read(),8,4,8,dev.adapter);
	ack(pipe.read(),8,1,1,0); second.verify(dev.e.get(),dev.f.get(),8,4,0xff556677);
	// Peer disconnect: no pending slot; copy attempt may succeed but Ack fails.
	CloseHandle(pipe.client.h); pipe.client.h=nullptr;
	begin=std::chrono::steady_clock::now();
	Sleep(1); prod.frame(dev.d.get(),dev.c.get(),new_src.get()); prod.frame(dev.d.get(),dev.c.get(),new_src.get());
	require(std::chrono::steady_clock::now()-begin<std::chrono::seconds(2),"peer disconnect deadline");
	DWORD handle_flags=0;
	require(!GetHandleInformation(server_value,&handle_flags) && GetLastError()==ERROR_INVALID_HANDLE,"producer did not retire disconnected pipe");
	prod.close();
	std::cout<<"MAME_NATIVE_RASTER_HELPER hardware=1 compared=64 acked_producer_copies=3 busy=8 resize=1 disconnected=1 nowait_full=1 optout=separate\n";
	return 0;
}
catch(std::exception const &e) { std::cerr<<e.what()<<"\n"; return 1; }
