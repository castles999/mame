// license:BSD-3-Clause
#ifndef MAME_RENDER_BGFX_NATIVE_RASTER_D3D11_H
#define MAME_RENDER_BGFX_NATIVE_RASTER_D3D11_H
#pragma once
// Prototype: call ONLY on BGFX D3D11 render thread with a canonical screen
// texture and its owning immediate context, never on emulation/API thread.
#include "native_raster_protocol.h"
#ifdef _WIN32
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <memory>
#include <utility>

namespace native_raster_export {
template<class T> struct release_com { void operator()(T *p) const { if(p) p->Release(); } };
template<class T> using com = std::unique_ptr<T,release_com<T>>;
class d3d11_slot
{
public:
	d3d11_slot() = default;
	d3d11_slot(d3d11_slot const &)=delete;
	d3d11_slot &operator=(d3d11_slot const &)=delete;
	~d3d11_slot() { reset(); }
	void reset()
	{
		m_mutex.reset(); m_texture.reset(); m_device.reset();
		if(m_handle) CloseHandle(m_handle);
		m_handle=nullptr; m_active=false; m_width=m_height=0; m_adapter=0;
	}
	bool open(ID3D11Device *device,word adapter,unsigned w,unsigned h,word generation)
	{
		if(m_active || !device || !generation || !adapter || !w || !h || w>1024 || h>1024) return false;
		IDXGIDevice *dx=nullptr;
		if(FAILED(device->QueryInterface(IID_PPV_ARGS(&dx)))) return false;
		com<IDXGIDevice> dx_owner(dx);
		IDXGIAdapter *ad=nullptr;
		if(FAILED(dx->GetAdapter(&ad))) return false;
		com<IDXGIAdapter> ad_owner(ad);
		IDXGIAdapter1 *ad1=nullptr;
		if(FAILED(ad->QueryInterface(IID_PPV_ARGS(&ad1)))) return false;
		com<IDXGIAdapter1> ad1_owner(ad1);
		DXGI_ADAPTER_DESC1 desc{};
		if(FAILED(ad1->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) return false;
		word const actual=word(desc.AdapterLuid.LowPart)|(word(std::uint32_t(desc.AdapterLuid.HighPart))<<32);
		if(actual!=adapter) return false;
		D3D11_TEXTURE2D_DESC td{};
		td.Width=w; td.Height=h; td.ArraySize=1; td.MipLevels=1;
		td.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS; td.SampleDesc.Count=1;
		td.Usage=D3D11_USAGE_DEFAULT; td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
		td.MiscFlags=D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
		ID3D11Texture2D *tex=nullptr;
		if(FAILED(device->CreateTexture2D(&td,nullptr,&tex))) return false;
		com<ID3D11Texture2D> texture(tex);
		IDXGIResource1 *res=nullptr;
		if(FAILED(tex->QueryInterface(IID_PPV_ARGS(&res)))) return false;
		com<IDXGIResource1> resource(res);
		IDXGIKeyedMutex *mu=nullptr;
		if(FAILED(tex->QueryInterface(IID_PPV_ARGS(&mu)))) return false;
		com<IDXGIKeyedMutex> mutex(mu);
		HANDLE handle=nullptr;
		if(FAILED(res->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&handle))) return false;
		device->AddRef(); m_device.reset(device); m_texture=std::move(texture); m_mutex=std::move(mutex);
		m_handle=handle; m_adapter=adapter; m_width=w; m_height=h; m_epoch=epoch(generation); m_active=true;
		return true;
	}
	packet hello() const
	{
		if(!m_active) return {};
		return make(kind::hello,m_epoch.generation(),m_adapter,(word(m_width)<<32)|m_height,
			GetCurrentProcessId(),reinterpret_cast<std::uintptr_t>(m_handle));
	}
	enum class result { rejected, busy, submitted, lost };
	result copy(ID3D11DeviceContext *ctx,ID3D11Texture2D *source,word gen,word seq,word stamp)
	{
		if(!m_active || !ctx || !source || !m_epoch.accepts(gen,seq,stamp) ||
			ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE || source==m_texture.get()) return result::rejected;
		ID3D11Device *a=nullptr,*b=nullptr;
		ctx->GetDevice(&a); source->GetDevice(&b);
		com<ID3D11Device> ao(a),bo(b);
		if(a!=m_device.get() || b!=m_device.get()) return result::rejected;
		D3D11_TEXTURE2D_DESC sd{}; source->GetDesc(&sd);
		if(sd.Width!=m_width || sd.Height!=m_height || sd.ArraySize!=1 || sd.MipLevels!=1 ||
			sd.SampleDesc.Count!=1 || sd.SampleDesc.Quality!=0 ||
			(sd.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && sd.Format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
			 sd.Format!=DXGI_FORMAT_B8G8R8A8_TYPELESS)) return result::rejected;
		HRESULT hr=m_mutex->AcquireSync(0,0);
		if(hr==WAIT_TIMEOUT) return result::busy;
		if(hr!=S_OK) { reset(); return result::lost; }
		// One native-size GPU copy, not another CPU upload or readback.
		ctx->CopyResource(m_texture.get(),source);
		ctx->Flush();
		if(m_mutex->ReleaseSync(1)!=S_OK || FAILED(m_device->GetDeviceRemovedReason())) { reset(); return result::lost; }
		m_epoch.commit(gen,seq,stamp);
		return result::submitted;
	}
private:
	com<ID3D11Device> m_device;
	com<ID3D11Texture2D> m_texture;
	com<IDXGIKeyedMutex> m_mutex;
	HANDLE m_handle=nullptr;
	word m_adapter=0;
	unsigned m_width=0,m_height=0;
	epoch m_epoch{0};
	bool m_active=false;
};
} // namespace native_raster_export
#endif
#endif
