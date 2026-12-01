#include "satsolv/parity.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

int main(int argc,char** argv){
    try{
        if(argc!=3&&(argc!=4||(std::string(argv[3])!="--locality"&&std::string(argv[3])!="--sliced"))){std::cerr<<"usage: satsolv_parity_lrat INPUT.cnf OUTPUT.lrat [--locality|--sliced]\n";return 1;}
        const std::filesystem::path input=argv[1],output=argv[2];
        if(std::filesystem::absolute(input).lexically_normal()==std::filesystem::absolute(output).lexically_normal()||
           (std::filesystem::exists(output)&&std::filesystem::equivalent(input,output)))
            throw std::invalid_argument("proof output must differ from input");
        const auto start=std::chrono::steady_clock::now();
        const auto formula=satsolv::parse_dimacs(input);
        const auto stop=[&]{return std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()>=50.0;};
        const auto r=satsolv::refute_parity(formula,100000000,stop,true,true,argc==4,argc==4&&std::string(argv[3])=="--sliced");
        if(!r.refuted){
            std::cout<<"s UNKNOWN\n";
            std::cout<<"c PARITY_FAILURE {\"equations\":"<<r.equations<<",\"dependency_rows\":"<<r.dependency_rows
                     <<",\"abort_reason\":"<<r.abort_reason<<",\"work\":"<<r.work
                     <<",\"attempted_records\":"<<r.attempted_records<<",\"attempted_literals\":"<<r.attempted_literals<<"}\n";
            return 0;
        }
        (void)satsolv::write_parity_lrat(r,formula.clauses.size(),output);
        std::cout<<"s UNSATISFIABLE\n";
        std::cout<<"c PARITY_LRAT {\"equations\":"<<r.equations<<",\"dependency_rows\":"<<r.dependency_rows
                 <<",\"extensions\":"<<r.extensions<<",\"additions\":"<<r.proof.size()
                 <<",\"deletions\":"<<r.deletions.size()<<",\"pruned_records\":"<<r.pruned_records<<",\"work\":"<<r.work<<"}\n";
        return 20;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
