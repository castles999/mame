// license:BSD-3-Clause
#include "native_raster_protocol.h"
using namespace native_raster_export;
constexpr source_info normal{1,320,224,320,0,true,false,false,false,true};
static_assert(eligible(normal));
constexpr bool reject_inputs()
{
	auto s=normal;
	s.screens=2; if(eligible(s)) return false; s=normal;
	s.width=0; if(eligible(s)) return false; s=normal;
	s.height=1025; if(eligible(s)) return false; s=normal;
	s.rowpixels++; if(eligible(s)) return false; s=normal;
	s.margin=1; if(eligible(s)) return false; s=normal;
	s.bgra=false; if(eligible(s)) return false; s=normal;
	s.needs_conversion=true; if(eligible(s)) return false; s=normal;
	s.needs_adjust=true; if(eligible(s)) return false; s=normal;
	s.tinted=true; if(eligible(s)) return false; s=normal;
	s.unit_factors=false; return !eligible(s);
}
static_assert(reject_inputs());
constexpr bool test_epoch()
{
	epoch e(7);
	if(!e.accepts(7,1,100) || e.accepts(0,1,100) || e.accepts(7,0,100)) return false;
	// Busy leaves the same event eligible.
	if(!e.accepts(7,1,100) || !e.commit(7,1,100)) return false;
	if(e.accepts(7,1,101)||e.accepts(7,2,100)||e.accepts(8,2,102)) return false;
	if(!e.commit(7,3,133)||e.accepts(7,2,134)) return false;
	return !e.accepts(7,4,std::numeric_limits<word>::max()) && !epoch(0).accepts(0,1,1) && epoch(8).accepts(8,1,1);
}
static_assert(test_epoch());
constexpr auto p=make(kind::hello,7,9,(word(320)<<32)|224,123,456);
static_assert(p.magic==magic && p.version==1 && p.kind==1 && p.sequence==9 && p.value==456);
static_assert(is(p,kind::hello,7) && !is(p,kind::hello,8) && !is(p,kind::ack,7));
int main() {}
