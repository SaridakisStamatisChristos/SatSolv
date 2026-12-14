#include "satsolv/input.hpp"
#include "satsolv/parser.hpp"
#include <array>
#include <fstream>
#include <random>
#include <stdexcept>
#include <system_error>
#include <cstdint>
#ifdef SATSOLV_ZLIB
#include <zlib.h>
#endif
#ifdef SATSOLV_LZMA
#include <lzma.h>
#endif
namespace satsolv {
TemporaryDirectory::TemporaryDirectory(){
    std::random_device entropy;
    const auto root=std::filesystem::temp_directory_path();
    for(unsigned i=0;i<64;++i){
        const auto candidate=root/("satsolv-"+std::to_string(entropy())+"-"+std::to_string(entropy()));
        std::error_code ec;
        if(std::filesystem::create_directory(candidate,ec)){
#ifndef _WIN32
            std::filesystem::permissions(candidate,std::filesystem::perms::owner_all,std::filesystem::perm_options::replace,ec);
            if(ec){std::error_code ignored;std::filesystem::remove(candidate,ignored);throw std::runtime_error("cannot protect temporary directory");}
#endif
            path_=candidate;return;
        }
        if(ec&&ec!=std::errc::file_exists)throw std::runtime_error("cannot create temporary directory: "+ec.message());
    }
    throw std::runtime_error("temporary directory collision limit");
}
TemporaryDirectory::~TemporaryDirectory(){std::error_code ec;std::filesystem::remove_all(path_,ec);}
namespace {
#if defined(SATSOLV_ZLIB) || defined(SATSOLV_LZMA)
constexpr std::uint64_t output_cap=16ULL*1024*1024*1024;
void write_chunk(std::ofstream& out,const unsigned char* data,std::size_t n,std::uint64_t& total){
    if(n>output_cap-total)throw ParseError("decompressed CNF exceeds 16 GiB limit");
    out.write(reinterpret_cast<const char*>(data),static_cast<std::streamsize>(n));
    if(!out)throw ParseError("decompressed CNF write failed");
    total+=n;
}
#endif
#ifdef SATSOLV_ZLIB
void gzip(std::ifstream& in,std::ofstream& out){
    z_stream z{};
    if(inflateInit2(&z,15+16)!=Z_OK)throw ParseError("gzip decoder initialization failed");
    struct Guard{z_stream* p;~Guard(){inflateEnd(p);}} guard{&z};
    std::array<unsigned char,65536> src{},dst{};std::uint64_t total=0;
    bool eof=false,complete=false;
    for(;;){
        if(!z.avail_in&&!eof){
            in.read(reinterpret_cast<char*>(src.data()),static_cast<std::streamsize>(src.size()));
            if(in.bad())throw ParseError("gzip input read error");
            z.next_in=src.data();z.avail_in=static_cast<uInt>(in.gcount());eof=in.eof();
        }
        if(complete){
            if(!z.avail_in&&eof)break;
            auto* p=z.next_in;const auto n=z.avail_in;
            if(inflateReset2(&z,15+16)!=Z_OK)throw ParseError("gzip reset failed");
            z.next_in=p;z.avail_in=n;complete=false;
        }
        z.next_out=dst.data();z.avail_out=static_cast<uInt>(dst.size());
        const auto before=z.avail_in;const int rc=inflate(&z,Z_NO_FLUSH);
        const auto n=dst.size()-z.avail_out;
        write_chunk(out,dst.data(),n,total);
        if(rc==Z_STREAM_END){complete=true;continue;}
        if(rc!=Z_OK&&rc!=Z_BUF_ERROR)throw ParseError("invalid gzip stream");
        if(before==z.avail_in&&!n&&(eof||z.avail_in))throw ParseError("truncated gzip stream");
    }
}
#endif
#ifdef SATSOLV_LZMA
void xz(std::ifstream& in,std::ofstream& out){
    lzma_stream z=LZMA_STREAM_INIT;
    if(lzma_stream_decoder(&z,256ULL*1024*1024,LZMA_CONCATENATED)!=LZMA_OK)
        throw ParseError("xz decoder initialization failed");
    struct Guard{lzma_stream* p;~Guard(){lzma_end(p);}} guard{&z};
    std::array<unsigned char,65536> src{},dst{};std::uint64_t total=0;bool eof=false;
    for(;;){
        if(!z.avail_in&&!eof){
            in.read(reinterpret_cast<char*>(src.data()),static_cast<std::streamsize>(src.size()));
            if(in.bad())throw ParseError("xz input read error");
            z.next_in=src.data();z.avail_in=static_cast<std::size_t>(in.gcount());eof=in.eof();
        }
        z.next_out=dst.data();z.avail_out=dst.size();
        const auto before=z.avail_in;
        const auto rc=lzma_code(&z,eof?LZMA_FINISH:LZMA_RUN);
        const auto n=dst.size()-z.avail_out;write_chunk(out,dst.data(),n,total);
        if(rc==LZMA_STREAM_END)break;
        if(rc!=LZMA_OK||(before==z.avail_in&&!n&&(eof||z.avail_in)))
            throw ParseError("invalid, truncated or over-memory-limit xz stream");
    }
}
#endif
}
PreparedInput::PreparedInput(const std::filesystem::path& input):path_(input){
    const auto ext=input.extension();
    if(ext!=".gz"&&ext!=".xz")return;
#ifndef SATSOLV_ZLIB
    if(ext==".gz")throw ParseError("gzip support requires zlib at build time");
#endif
#ifndef SATSOLV_LZMA
    if(ext==".xz")throw ParseError("xz support requires liblzma at build time");
#endif
    std::ifstream in(input,std::ios::binary);
    if(!in)throw ParseError("cannot open compressed CNF");
    temporary_=std::make_unique<TemporaryDirectory>();path_=temporary_->path()/"input.cnf";
    std::ofstream out(path_,std::ios::binary|std::ios::trunc);
    if(!out)throw ParseError("cannot create decompressed CNF");
#ifdef SATSOLV_ZLIB
    if(ext==".gz")gzip(in,out);
#endif
#ifdef SATSOLV_LZMA
    if(ext==".xz")xz(in,out);
#endif
    out.close();if(!out)throw ParseError("decompressed CNF close failed");
}
} // namespace satsolv
