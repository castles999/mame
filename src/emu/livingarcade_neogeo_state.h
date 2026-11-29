// license:BSD-3-Clause
// CAP19.2: opt-in observed render-state snapshots and sparse changes.
// Private diagnostic only. Never changes renderer, emulation or capture witness.
#ifndef MAME_EMU_LIVINGARCADE_NEOGEO_STATE_H
#define MAME_EMU_LIVINGARCADE_NEOGEO_STATE_H
#include "livingarcade_scanline_command.h"
namespace livingarcade_neogeo_state {
using namespace livingarcade_scanline_command;
inline bool enabled(){
    static const bool v=[](){const char *p=std::getenv("LIVINGARCADE_NEOGEO_STATE");return p&&std::strcmp(p,"1")==0;}();
    return v&&tile_mode()&&identity_mode()&&chunks().valid;
}
// One state stream per observation source. Independent checkpoint at chunk
// boundaries. State is sampled at draw, not inferred from frame-end writes.
template<class T> struct observed_words {
    chunk_stream stream;
    std::vector<T> previous;
    observed_words(const char *n,const char *m):stream(n,m){}
    void observe(u64 frame,unsigned row,const T *data,unsigned n,const u32 *regs,unsigned nr){
        if(!enabled()||!capture_frame(frame))return;
        writer &out=stream.get(frame);
        if(!out.f||out.failed||out.capped)return;
        if(!data||n==0||n>0x10000||nr>16||row>=1024||out.count>=max_scanlines){out.capped=true;return;}
        const bool key=out.count==0;
        if(!key&&previous.size()!=n){out.failed=true;return;}
        std::vector<unsigned> changed;
        if(key){previous.assign(data,data+n);}
        else for(unsigned i=0;i<n;++i)if(previous[i]!=data[i])changed.push_back(i);
        const u32 count=key?n:u32(changed.size());
        const u64 payload=u64(count)*(sizeof(T)+(key?0:4));
        if(out.bytes+32+4*nr+payload+12>max_file){out.capped=true;return;}
        out.write("OBS1",4);out.integer(frame,8);out.integer(row,4);
        out.integer(key?1:0,4);out.integer(n,4);out.integer(nr,4);out.integer(count,4);
        for(unsigned i=0;i<nr;++i)out.integer(regs[i],4);
        if(key)for(unsigned i=0;i<n;++i)out.integer(data[i],sizeof(T));
        else for(unsigned i:changed){out.integer(i,4);out.integer(data[i],sizeof(T));previous[i]=data[i];}
        ++out.count;
    }
};
inline void sprite_state(u64 frame,unsigned row,const u16 *vram,const u32 *regs,unsigned nr){
    static observed_words<u16> s("vram.private.bin","LAVR0001");
    s.observe(frame,row,vram,0x8800,regs,nr);
}
inline void palette_state(u64 frame,unsigned row,const u16 *ram,const u32 *regs,unsigned nr){
    static observed_words<u16> s("palette-state.private.bin","LAPS0001");
    s.observe(frame,row,ram,0x2000,regs,nr);
}
inline void resolved_pens(u64 frame,unsigned row,const u32 *pens){
    static observed_words<u32> s("pens.private.bin","LAPE0001");
    s.observe(frame,row,pens,0x1000,nullptr,0);
}
}
#endif
