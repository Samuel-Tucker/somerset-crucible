#include "upstream/bdvp8_c2_spec.h"
#include <cstdio>
int main(){bdvp8_world w;bdvp8_world_build(&w,20261206,0);
 puts("#pragma once\nnamespace s5 { static const unsigned char training[192]={");
 for(unsigned i=0;i<192;++i)printf("%u,",w.train_list[i]);
 puts("};}");}
