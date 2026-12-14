#include "ipasir.h"
#include <cassert>
#include <iostream>
static void clause(void* s,std::initializer_list<int> lits){for(int l:lits)ipasir_add(s,l);ipasir_add(s,0);}
static int terminate(void*){return 1;}
static void learn(void* p,int* row){
    auto* n=static_cast<int*>(p);++*n;
    for(int i=0;i<65;++i)if(row[i]==0)return;
    assert(false);
}
int main(){
    void* s=ipasir_init();assert(s&&ipasir_signature());
    clause(s,{-1,2,3});clause(s,{-1,-2,3});clause(s,{-1,2,-3});clause(s,{-1,-2,-3});
    int learned=0;ipasir_set_learn(s,&learned,64,learn);
    ipasir_assume(s,1);assert(ipasir_solve(s)==20&&ipasir_failed(s,1)==1&&ipasir_failed(s,-1)==0);
    assert(learned>0&&ipasir_val(s,1)==0);
    assert(ipasir_solve(s)==10&&ipasir_val(s,1)==-1&&ipasir_failed(s,1)==0);
    ipasir_assume(s,-1);assert(ipasir_val(s,1)==0&&ipasir_solve(s)==10);
    ipasir_assume(s,2);ipasir_assume(s,-2);assert(ipasir_solve(s)==20&&ipasir_failed(s,2)&&ipasir_failed(s,-2));
    assert(ipasir_solve(s)==10);
    ipasir_set_terminate(s,nullptr,terminate);assert(ipasir_solve(s)==0);
    ipasir_set_terminate(s,nullptr,nullptr);assert(ipasir_solve(s)==10);
    clause(s,{1});assert(ipasir_solve(s)==20);ipasir_release(s);
    s=ipasir_init();assert(s);clause(s,{});assert(ipasir_solve(s)==20);ipasir_release(s);
    std::cout<<"PASS incremental assumptions, guarded learnt cache/callback, model, failed core, termination\n";
}
