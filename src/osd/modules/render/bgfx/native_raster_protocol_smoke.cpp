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
constexpr bool test_plan()
{
	auto a=plan_source(raster_format::argb32,1,320,224,false,false,true);
	auto r=plan_source(raster_format::rgb32,1,320,224,false,false,false);
	auto ra=plan_source(raster_format::rgb32,1,320,224,true,true,false);
	auto i=plan_source(raster_format::indexed16,1,256,224,true,false,false);
	return a.valid && a.passes==0 && r.valid && r.passes==1 && ra.valid && ra.passes==2 &&
		i.valid && i.passes==1 && !plan_source(raster_format::indexed16,1,256,224,false,false,false).valid &&
		!plan_source(raster_format::unsupported,1,320,224,false,false,true).valid &&
		!plan_source(raster_format::rgb32,2,320,224,false,false,false).valid &&
		!plan_source(raster_format::rgb32,1,1025,224,false,false,false).valid &&
		!plan_source(raster_format::argb32,1,320,224,false,true,true).valid &&
		!plan_source(raster_format::argb32,1,320,224,false,false,false).valid;
}
static_assert(test_plan());
static_assert(expected_stage(0,1,raster_stage::convert) && expected_stage(1,2,raster_stage::adjust));
static_assert(!expected_stage(1,1,raster_stage::adjust) && !expected_stage(0,2,raster_stage::adjust));
static_assert(canonical_target(320,224,320,224,true,true,true,true));
static_assert(!canonical_target(320,224,640,448,true,true,true,true));
static_assert(!canonical_target(320,224,320,224,false,true,true,true));
static_assert(!canonical_target(320,224,320,224,true,false,true,true));
static_assert(!canonical_target(320,224,320,224,true,true,false,true));
static_assert(!canonical_target(320,224,320,224,true,true,true,false));
static_assert(parse_positive("1")==1 && parse_positive("18446744073709551615")==std::numeric_limits<word>::max());
static_assert(!parse_positive("18446744073709551616") && !parse_positive("0") && !parse_positive("01") &&
	!parse_positive("-1") && !parse_positive("1x") && !parse_positive("") && !parse_positive(nullptr));
static_assert(next_generation(7)==8 && !next_generation(0) && !next_generation(std::numeric_limits<word>::max()));
static_assert(push_version==2 && version==1);
int main() {}
