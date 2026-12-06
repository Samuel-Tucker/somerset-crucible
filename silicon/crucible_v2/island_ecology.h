#pragma once
// Population mechanics independent of the world's encoding. The frozen-world adapter
// supplies action outcomes, charges, rewards and the explicit surprise flag.
namespace ecology {
struct Packet { unsigned lo, hi; };
struct Account { unsigned energy, reserve; };
struct Settlement { unsigned paid, earned, inherited; bool starved, replaced; };

inline unsigned transfer(unsigned &source, unsigned &destination, unsigned demand) {
    unsigned amount=source<demand ? source : demand;
    unsigned room=~destination;
    if(amount>room) amount=room;
    source-=amount;
    destination+=amount;
    return amount;
}

// A worker's account is single-owner. On death the caller replaces the genome
// with the nominated donor and clears episode history before any more actions.
inline Settlement settle(Account &a, unsigned charge, unsigned reward,
                         unsigned endowment) {
    Settlement s={0,0,0,false,false};
    s.paid=transfer(a.energy,a.reserve,charge);
    s.starved=a.energy==0;
    if(s.starved) {
        s.inherited=transfer(a.reserve,a.energy,endowment);
        s.replaced=s.inherited>0;
    } else {
        s.earned=transfer(a.reserve,a.energy,reward);
    }
    return s;
}

inline void acceptPacket(bool surprise, bool accepted, const Packet &received,
                         unsigned sender[8], unsigned receiver[8]) {
    if(surprise && accepted) {
        // Packet halves are opaque cultural codons. Bank selectors are independent.
        sender[received.lo>>29]=received.lo;
        receiver[received.hi>>29]=received.hi;
    }
}
}

