// license:BSD-3-Clause
#ifndef MAME_RENDER_BGFX_NATIVE_RASTER_IPC_H
#define MAME_RENDER_BGFX_NATIVE_RASTER_IPC_H
#pragma once
#include "native_raster_d3d11.h"
#ifdef _WIN32
#include <chrono>
#include <cstdint>

namespace native_raster_export {
struct inherited_config
{
	word pipe=0, adapter=0, generation=0;
	bool valid() const { return pipe && pipe<=UINTPTR_MAX && adapter && generation; }
};
inline word env_positive(char const *name)
{
	char value[32]{};
	const DWORD n=GetEnvironmentVariableA(name,value,DWORD(sizeof(value)));
	return n && n<sizeof(value)?parse_positive(value):0;
}
inline inherited_config const &config()
{
	// Launcher passes all three values only to its exact child process.
	static const inherited_config c{env_positive("MAME_NATIVE_RASTER_PIPE"),
		env_positive("MAME_NATIVE_RASTER_ADAPTER"),env_positive("MAME_NATIVE_RASTER_GENERATION")};
	return c;
}
class producer
{
public:
	~producer() { close(); }
	void close()
	{
		m_slot.reset();
		if(m_pipe) CloseHandle(m_pipe);
		m_pipe=nullptr;
		m_stopped=true;
	}
	void frame(ID3D11Device *device,ID3D11DeviceContext *context,ID3D11Resource *resource)
	{
		if(m_stopped || !device || !context || !resource) return;
		if(!m_pipe && !open_pipe()) { close(); return; }
		ID3D11Texture2D *raw=nullptr;
		if(FAILED(resource->QueryInterface(IID_PPV_ARGS(&raw)))) { close(); return; }
		com<ID3D11Texture2D> source(raw);
		D3D11_TEXTURE2D_DESC desc{}; raw->GetDesc(&desc);
		if(!desc.Width || !desc.Height || desc.Width>1024 || desc.Height>1024 ||
			desc.ArraySize!=1 || desc.MipLevels!=1 || desc.SampleDesc.Count!=1 ||
			(desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
			desc.Format!=DXGI_FORMAT_B8G8R8A8_TYPELESS)) { close(); return; }

		if(device!=m_device || desc.Width!=m_width || desc.Height!=m_height)
		{
			// Never re-use a generation or handle across geometry/device change.
			m_slot.reset();
			m_generation=m_generation?next_generation(m_generation):config().generation;
			if(!m_generation || !m_slot.open(device,config().adapter,desc.Width,desc.Height,m_generation))
			{ close(); return; }
			m_width=desc.Width; m_height=desc.Height; m_device=device;
			m_sequence=m_stamp=m_copies=m_busy=0;
			if(!send(m_slot.hello())) { close(); return; }
		}

		using ticks=std::chrono::duration<std::int64_t,std::ratio<1,10000000>>;
		const auto now=std::chrono::duration_cast<ticks>(std::chrono::steady_clock::now().time_since_epoch()).count();
		if(now<0 || m_sequence==std::numeric_limits<word>::max()) { close(); return; }
		const word stamp=word(now);
		if(m_sequence && stamp<=m_stamp) return;
		++m_sequence; m_stamp=stamp;
		const auto result=m_slot.copy(context,raw,m_generation,m_sequence,stamp);
		if(result==d3d11_slot::result::busy) { ++m_busy; return; }
		if(result!=d3d11_slot::result::submitted) { close(); return; }
		++m_copies;
		// One push Ack per completed publication. status is producer native-GPU
		// copy count, value is producer busy-drop count, both per epoch.
		if(!send(make(kind::ack,m_generation,m_sequence,stamp,m_copies,m_busy))) close();
	}
private:
	bool open_pipe()
	{
		auto const &cfg=config();
		if(!cfg.valid()) return false;
		HANDLE pipe=reinterpret_cast<HANDLE>(std::uintptr_t(cfg.pipe));
		DWORD flags=0,out_size=0,info=0;
		// Only inherited, message-mode server handles (duplex access for mode queries). No name lookup,
		// no connection open, no blocking-mode fallback.
		if(GetFileType(pipe)!=FILE_TYPE_PIPE || !GetHandleInformation(pipe,&flags) ||
			!(flags&HANDLE_FLAG_INHERIT) || !GetNamedPipeInfo(pipe,&info,&out_size,nullptr,nullptr) ||
			!(info&PIPE_TYPE_MESSAGE) || !(info&PIPE_SERVER_END) || out_size<sizeof(packet)) return false;
		m_pipe=pipe;
		DWORD mode=PIPE_NOWAIT|PIPE_READMODE_MESSAGE,observed=0;
		if(!SetHandleInformation(pipe,HANDLE_FLAG_INHERIT,0) ||
			!SetNamedPipeHandleState(pipe,&mode,nullptr,nullptr) ||
			!GetNamedPipeHandleStateW(pipe,&observed,nullptr,nullptr,nullptr,nullptr,0) ||
			!(observed&PIPE_NOWAIT) || !(observed&PIPE_READMODE_MESSAGE)) return false;
		return true;
	}
	bool send(packet p)
	{
		// PIPE_NOWAIT message-mode writes are all-or-none, never wait for reader.
		// Fail closed on a full/disconnected pipe instead of holding a frame
		// whose key=1 notification could not reach its owner.
		p.version=push_version;
		DWORD written=0;
		return m_pipe && WriteFile(m_pipe,&p,DWORD(sizeof(p)),&written,nullptr) && written==sizeof(p);
	}
	d3d11_slot m_slot;
	HANDLE m_pipe=nullptr;
	ID3D11Device *m_device=nullptr; // identity only; slot owns the reference
	word m_generation=0,m_sequence=0,m_stamp=0,m_copies=0,m_busy=0;
	unsigned m_width=0,m_height=0;
	bool m_stopped=false;
};
inline void render_callback(void *device,void *context,void *resource)
{
	static producer instance;
	if(!device || !context || !resource) instance.close();
	else instance.frame(static_cast<ID3D11Device*>(device),static_cast<ID3D11DeviceContext*>(context),static_cast<ID3D11Resource*>(resource));
}
} // namespace native_raster_export
#endif
#endif
