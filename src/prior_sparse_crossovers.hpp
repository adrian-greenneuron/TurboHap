#pragma once
#include "ordered_crossovers.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <unistd.h>

namespace prior_hot {
// A chromosome owns each of its segments and visits animals in increasing order.
// A slot has one 32-bit descriptor. Only emitted 80-byte records occupy the arena.
class SparseCrossoverBatch {
    static constexpr size_t bytes=80, max_count=4;
    static constexpr uint32_t external=uint32_t(1)<<31;
    size_t segments_, rows_, per_segment_=0;
    std::unique_ptr<findhap::OrderedCrossoverBatch> legacy_;
    std::unique_ptr<uint32_t[]> descriptor_,cursor_;
    std::unique_ptr<char[]> records_;
    std::once_flag initial_;
    int spill_fd_=-1;
    static void transfer(int fd,void* data,size_t length,off_t offset,bool write) {
        char* p=static_cast<char*>(data);
        while(length){
            const auto n=write ? ::pwrite(fd,p,length,offset) : ::pread(fd,p,length,offset);
            if(n<0 && errno==EINTR)continue;
            if(n<=0)throw std::runtime_error(write?"cannot write crossover spill":"cannot read crossover spill");
            p+=n;length-=size_t(n);offset+=n;
        }
    }
    void spill(size_t slot,int count,const char* data) {
        std::call_once(initial_,[&]{
            char name[]=".turbohap-prior-cross-XXXXXX";
            spill_fd_=::mkstemp(name);
            if(spill_fd_<0)throw std::runtime_error("cannot open bounded crossover overflow");
            if(::unlink(name)!=0){::close(spill_fd_);spill_fd_=-1;throw std::runtime_error("cannot unlink crossover spill");}
        });
        transfer(spill_fd_,const_cast<char*>(data),size_t(count)*bytes,off_t(slot)*max_count*bytes,true);
    }
    template<class Write> bool order(size_t n,Write put) const {
        if(n>rows_)throw std::out_of_range("invalid sparse crossover row count");
        char scratch[max_count*bytes];
        for(size_t row=0;row<n;++row)for(size_t seg=0;seg<segments_;++seg) {
            const size_t slot=seg*rows_+row;
            const uint32_t word=descriptor_[slot];
            const unsigned count=word&7;
            if(!count)continue;
            const char* text;
            if(word&external){
                transfer(spill_fd_,scratch,count*bytes,off_t(slot)*max_count*bytes,false);
                text=scratch;
            }else text=records_.get()+(seg*per_segment_+(word>>3))*bytes;
            for(unsigned k=0;k<count;++k)if(!put(seg,text+k*bytes))return false;
        }
        return true;
    }
public:
    static size_t capacity(size_t segments,size_t budget=FINDHAP_CROSSOVER_BATCH_BYTES) {
        // Keep at least half the budget for events. Each segment also has one cursor.
        if(!segments || segments>budget/(3*sizeof(uint32_t)))return 0;
        const size_t words=budget/(segments*sizeof(uint32_t));
        return std::min(size_t(FINDHAP_CROSSOVER_BATCH_ROWS),(words-1)/2);
    }
    SparseCrossoverBatch(size_t segments,size_t budget,bool sparse=true):segments_(segments),rows_(capacity(segments,budget)){
        if(!sparse){legacy_=std::make_unique<findhap::OrderedCrossoverBatch>(segments,budget);rows_=legacy_->rows();return;}
        if(!rows_)throw std::length_error("exceeded sparse crossover budget");
        const size_t metadata=segments*(rows_+1)*sizeof(uint32_t);
        per_segment_=(budget-metadata)/segments/bytes;
        if(per_segment_>=(external>>3))throw std::length_error("crossover offset exceeds descriptor");
        descriptor_.reset(new uint32_t[rows_*segments]);cursor_.reset(new uint32_t[segments]);
        records_.reset(new char[segments*per_segment_*bytes]);
    }
    ~SparseCrossoverBatch(){if(spill_fd_>=0)::close(spill_fd_);}
    size_t rows()const{return rows_;}
    size_t resident_bound()const{
        return legacy_?legacy_->resident_bound():segments_*((rows_+1)*sizeof(uint32_t)+per_segment_*bytes);
    }
    bool has_spilled()const{return spill_fd_>=0;}
    void capture(size_t row,size_t segment,int count,const char* data){
        if(legacy_){legacy_->capture(row,segment,count,data);return;}
        if(row>=rows_ || segment>=segments_ || count<0 || count>int(max_count))
            throw std::out_of_range("invalid sparse crossover slot/count");
        if(row==0)cursor_[segment]=0;
        const size_t slot=segment*rows_+row;
        if(!count){descriptor_[slot]=0;return;}
        auto& offset=cursor_[segment];
        if(size_t(count)<=per_segment_-offset){
            std::memcpy(records_.get()+(segment*per_segment_+offset)*bytes,data,size_t(count)*bytes);
            descriptor_[slot]=(offset<<3)|uint32_t(count);
            offset+=uint32_t(count);
        }else{
            spill(slot,count,data);
            descriptor_[slot]=external|uint32_t(count);
        }
    }
    bool emit_scoped(FILE* const* dest,size_t n)const{
        if(legacy_)return legacy_->emit_scoped(dest,n);
        return order(n,[&](size_t seg,const char* text){return dest[seg]&&std::fprintf(dest[seg],"%s\n",text)>=0;});
    }
    bool emit(FILE* dest,size_t n)const{
        if(legacy_)return legacy_->emit(dest,n);
#if FINDHAP_CROSSOVER_BATCH_WRITE
        char buffer[65536];size_t used=0;
        const auto flush=[&](){if(used&&std::fwrite(buffer,1,used,dest)!=used)return false;used=0;return true;};
        bool ok=order(n,[&](size_t,const char* text){
            const size_t len=std::strlen(text);
            if(used+len+1>sizeof(buffer)&&!flush())return false;
            std::memcpy(buffer+used,text,len);used+=len;buffer[used++]='\n';return true;
        });
        return ok&&flush();
#else
        return order(n,[&](size_t,const char* text){return std::fprintf(dest,"%s\n",text)>=0;});
#endif
    }
};
}
