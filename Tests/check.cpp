#include "Engine.h"
#include <iostream>
int main(){
    auto i=dn_input();
    std::cout<<i.device<<" "<<i.port<<" "<<i.format<<" "<<i.audio<<" "<<i.recommended<<" "<<i.problem<<"\n";
    return *i.problem ? 1:0;
}
