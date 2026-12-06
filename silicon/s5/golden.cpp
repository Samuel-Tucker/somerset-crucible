#include "isa.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
int main(int argc,char **argv){
    if(argc!=2)return 2;
    std::ifstream in(argv[1]);std::string line;unsigned vectors=0,diffs=0;
    while(std::getline(in,line)){
        std::istringstream row(line);std::string tag;unsigned index,program[16],reg=0,x,ops=0;
        if(!(row>>tag>>index)||tag!="V"||index!=vectors++||!(row>>tag)||tag!="bank")return 2;
        row>>std::hex;
        for(auto &code:program)if(!(row>>code))return 2;
        if(!(row>>tag)||tag!="in")return 2;
        for(unsigned i=0;i<8;i++){if(!(row>>x))return 2;reg|=x<<(4*i);}
        for(auto c:program){reg=s5::codon(reg,c);ops+=bool(c&15);}
        if(!(row>>tag)||tag!="out")return 2;
        for(unsigned i=0;i<8;i++){if(!(row>>x))return 2;diffs+=x!=((reg>>(4*i))&15);}
        if(!(row>>tag>>std::dec>>x)||tag!="ops")return 2;
        diffs+=x!=ops;
    }
    std::cout<<"{\"vectors\":"<<vectors<<",\"register_or_op_count_differences\":"<<diffs<<"}\n";
    return vectors!=256||diffs;
}
