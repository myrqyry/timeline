#include "rhythm-trigger-policy.h"
#include <stdexcept>
#include <iostream>
int main(){
    const auto check=[](bool ok){if(!ok)throw std::runtime_error("Rhythm gate regression");};
    check(mqr::resolveRhythmAction("", "start")=="start");
    check(mqr::resolveRhythmAction(mqr::noRhythmAction,"start").empty());
    check(mqr::resolveRhythmAction("stop","start")=="stop");
    check(mqr::resolveRhythmAction("","").empty());
    mqr::RhythmGate gate;
    check(gate.accept(3,1,true));
    check(!gate.accept(3,1,true));
    check(!gate.accept(0,-1,false));
    check(!gate.accept(3,1,true));
    check(!gate.accept(99,1,true));
    check(!gate.accept(3,99,true));
    check(gate.accept(4,1,true));
    check(gate.accept(3,2,true));
    gate.reset();
    check(gate.accept(3,2,true));
    std::cout<<"Rhythm trigger deduplication and validation PASS\n";
}
