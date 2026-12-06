#pragma once
#include "frozen/bdvp8_c2_spec.h"
namespace abi {
enum { cfg=sizeof(bdvp8_cfg)/4, tile=sizeof(bdvp8_tile)/4, offer=sizeof(bdvp8_offer)/4,
       world=(sizeof(bdvp8_world)+3)/4, scratch=sizeof(bdvp8_scratch)/4 };
static_assert(sizeof(bdvp8_tile)==tile*4 && sizeof(bdvp8_cfg)==cfg*4 &&
              sizeof(bdvp8_offer)==offer*4 && sizeof(bdvp8_scratch)==scratch*4,"u32 stream ABI");
struct alignas(4) World { bdvp8_world value; };
static_assert(sizeof(World)==world*4,"world padding");
}
