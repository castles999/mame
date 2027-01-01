// license:BSD-3-Clause
#ifndef MAME_RENDER_BGFX_NATIVE_RASTER_PROTOCOL_H
#define MAME_RENDER_BGFX_NATIVE_RASTER_PROTOCOL_H
#pragma once

#include <cstdint>
#include <limits>

namespace native_raster_export {
using word = std::uint64_t;
enum class kind : word { hello=1, publish=2, ack=3, busy=4, stop=5, hold_exit=6 };
constexpr word magic=0x4c41435254495043ull, version=1, push_version=2;
// R36 compatible 8 little-endian uint64 fields. No pointers in wire layout.
// Decimal ASCII only; no signs, whitespace, zero, leading zero or overflow.
constexpr word parse_positive(char const *s)
{
	if(!s || *s<'1' || *s>'9') return 0;
	word n=0;
	for(;*s;++s) {
		if(*s<'0'||*s>'9') return 0;
		const word digit=word(*s-'0');
		if(n>(std::numeric_limits<word>::max()-digit)/10) return 0;
		n=n*10+digit;
	}
	return n;
}
constexpr word next_generation(word n) { return n && n!=std::numeric_limits<word>::max()?n+1:0; }
struct packet { word magic,version,kind,generation,sequence,timestamp,status,value; };
static_assert(sizeof(packet)==64);
constexpr packet make(kind k,word generation,word sequence=0,word stamp=0,word status=0,word value=0)
{ return {magic,version,word(k),generation,sequence,stamp,status,value}; }
constexpr bool is(packet const &p,kind k,word generation)
{ return generation && p.magic==magic && p.version==version && p.kind==word(k) && p.generation==generation; }

struct source_info {
	unsigned screens,width,height,rowpixels,margin;
	bool bgra,needs_conversion,needs_adjust,tinted,unit_factors;
};
constexpr bool eligible(source_info const &s)
{
	return s.screens==1 && s.width>0 && s.height>0 && s.width<=1024 && s.height<=1024
		&& s.rowpixels==s.width && !s.margin && s.bgra && !s.needs_conversion
		&& !s.needs_adjust && !s.tinted && s.unit_factors;
}
// The upload may be packed/padded for conversion. It is never exported raw
// for RGB32 or indexed sources. Their canonical target must be exactly native.
enum class raster_format { unsupported, argb32, rgb32, indexed16 };
enum class raster_stage { none, convert, adjust };
struct raster_plan { bool valid=false; unsigned passes=0; };
constexpr raster_plan plan_source(raster_format format,unsigned screens,unsigned w,unsigned h,
	bool palette,bool tint,bool direct_eligible)
{
	if(screens!=1 || !w || !h || w>1024 || h>1024) return {};
	switch(format) {
	case raster_format::argb32: return !palette && !tint && direct_eligible ? raster_plan{true,0} : raster_plan{};
	case raster_format::rgb32: return {true,palette?2u:1u};
	case raster_format::indexed16: return palette ? raster_plan{true,1} : raster_plan{};
	default: return {};
	}
}
constexpr bool canonical_target(unsigned w,unsigned h,unsigned tw,unsigned th,
	bool bgra,bool guest,bool unit_scale,bool valid_handle)
{ return w && h && w==tw && h==th && bgra && guest && unit_scale && valid_handle; }
constexpr bool expected_stage(unsigned pass,unsigned count,raster_stage stage)
{ return (count==1 || count==2) && pass<count && stage==(pass==0?raster_stage::convert:raster_stage::adjust); }
// Production stamps are unsigned 100 ns ticks, not the R36 synthetic seq*166667.
// Busy never advances this gate. After device/geometry change retire the epoch.
class epoch
{
public:
	explicit constexpr epoch(word generation) : m_generation(generation) {}
	constexpr bool accepts(word generation,word sequence,word timestamp) const
	{
		return m_generation && generation==m_generation && sequence>m_sequence &&
			timestamp<=word(std::numeric_limits<std::int64_t>::max()) &&
			(!m_sequence || timestamp>m_timestamp);
	}
	constexpr bool commit(word generation,word sequence,word timestamp)
	{
		if (!accepts(generation,sequence,timestamp)) return false;
		m_sequence=sequence; m_timestamp=timestamp; return true;
	}
	constexpr word generation() const { return m_generation; }
private:
	word m_generation,m_sequence=0,m_timestamp=0;
};
} // namespace native_raster_export
#endif
