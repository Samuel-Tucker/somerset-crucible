#pragma once
#include "layout.hpp"
namespace s5 {
inline U choose(U a,U b,U p){return p?a:b;}
inline U rotate4(U x,U n){return ((x<<n)|(x>>(4-n)))&15;}
inline U reg(U r,U i){return (r>>(4*i))&15;}
// Dynamic index into 16 integer outcomes. Every codon executes the same control flow.
inline U codon(U regs,U c) {
    U d=(c>>4)&7, a=reg(regs,(c>>7)&7), b=reg(regs,(c>>10)&7);
    U imm=((c>>7)&8)|(c>>13), sh=(c>>13)&3, old=reg(regs,d);
    U v[16]={old,a,imm,a&b,a|b,a^b,a+b,a-b,~a,rotate4(a,sh),a>>sh,
             a&imm,a^imm,a<<sh,0u-U(a==b),old^(a&b)};
    U mask=15u<<(d*4);
    return (regs&~mask)|((v[c&15]&15)<<(4*d));
}
inline U bank(U regs,const U *genes,const U *macros) {
    for(U i=0;i<8;i+=2){
        // A marked first NOP delegates the four-codon module to one of four inherited macros.
        U x=genes[i],index=(x>>10)&6,call=U((x&0x800f)==0x8000);
        U lo=choose(macros[index],x,call),hi=choose(macros[index+1],genes[i+1],call);
        regs=codon(regs,lo&65535);regs=codon(regs,lo>>16);
        regs=codon(regs,hi&65535);regs=codon(regs,hi>>16);
    }
    return regs;
}
}
