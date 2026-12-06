#pragma once
// Architecture envelope in u32 words per worker. H reserves its largest requested value.
namespace layout {
enum { sender=0, receiver=8, blocks=16, history=24, shock=56, energy=57,
       reserve=58, replacements=59, packet=60, generation=62, surprise=63, words=64 };
}
