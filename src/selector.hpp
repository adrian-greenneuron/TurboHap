#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

// Pick the first panel once per segment and reuse it for the whole step.
namespace th_positions16 {
using U = uint64_t;
using Sites = std::array<int, 64>;

inline U mask(U x) {
 x=(x^(x>>30))*UINT64_C(0xbf58476d1ce4e5b9);
 x=(x^(x>>27))*UINT64_C(0x94d049bb133111eb);
 return x^(x>>31);
}

struct Selection {
 Sites sites{};
 Sites second{};
 std::array<Sites,4> later{};
 int more_count=0;
 int sample=0;
 void extend(int len,bool six=true) {
  if(len<=128||!sample)throw std::logic_error("not eligible for extension");
  int used=0;
  for(int b=0;b<64;++b) {
   const int lo=int(int64_t(b)*(len-64)/64),hi=int(int64_t(b+1)*(len-64)/64);
   int pick=lo+int(int64_t(5)*(hi-lo)/8)+used;
   while(used<64 && sites[used]<=pick){++used;++pick;}
   if(pick>=len||(b&&second[b-1]>=pick))throw std::logic_error("invalid extra sites");
   second[b]=pick;
  }
  // Successive equal-count bins over the remaining positions. Never re-use a position.
  more_count=six && len>=384 ? int(later.size()) : 0;
  std::vector<unsigned char> taken(len,0);
  for(int x:sites)taken[x]=1;
  for(int x:second)taken[x]=1;
  std::vector<int> remaining;remaining.reserve(len);
  for(int j=0;j<more_count;++j){
   remaining.clear();
   for(int x=0;x<len;++x)if(!taken[x])remaining.push_back(x);
   int available=int(remaining.size());
   if(available!=len-64*(2+j)||available<64)throw std::logic_error("bad panel complement");
   for(int i=0;i<64;++i){
    int lo=int(int64_t(i)*available/64),hi=int(int64_t(i+1)*available/64);
    int x=remaining[lo+5*(hi-lo)/8];
    if(taken[x])throw std::logic_error("overlapping panels");
    later[j][i]=x;
    taken[x]=1;
   }
  }
 }
};

struct Sample {
    std::vector<int> rows;

    Sample(int n, const int* eqns, bool active = true) {
        if (!active) return;
        constexpr U seed = UINT64_C(2026121617);
        int largest = 0;
        for (int i = 0; i < n; ++i) largest = std::max(largest, eqns[i]);
        std::vector<uint8_t> seen(size_t(largest) + 1, 0);
        std::vector<std::pair<U, int>> ranked;
        for (int i = 0; i < n; ++i) {
            if (eqns[i] <= 0 || seen[eqns[i]]) continue;
            ranked.emplace_back(mask(U(eqns[i]) ^ seed), i);
            seen[eqns[i]] = 1;
        }
        const size_t count = std::min<size_t>(1000, ranked.size());
        if (count < 2) return;
        std::partial_sort(ranked.begin(), ranked.begin()+count, ranked.end());
        rows.reserve(count);
        for (size_t i = 0; i < count; ++i) rows.push_back(ranked[i].second);
        std::sort(rows.begin(), rows.end());
    }
};

struct Context {
    Sample draw;
    std::vector<Selection> sites;
    Context(int n, const int* eqns, int segs, bool active = true)
        : draw(n, eqns, active), sites(segs + 1) {}
};

template<class Fetch>
inline void choose(Selection& out, const Sample& sample, int len, Fetch fetch) {
    if (sample.rows.size() < 2 || len <= 128) return;
    std::vector<int> aa(len), ab(len), bb(len);
    for (int row : sample.rows) {
        const int8_t* p = fetch(row);
        for (int i = 0; i < len; ++i) {
            aa[i] += p[i] == 0;
            bb[i] += p[i] == 2;
            ab[i] += p[i] == 1;
        }
    }
    // One site per bin. Strict comparison keeps the earliest site on a tie.
    for (int i = 0; i < 64; ++i) {
        const int lo = int(int64_t(i)*len/64), hi = int(int64_t(i+1)*len/64);
        int best = -1;
        for (int k = lo; k < hi; ++k) {
            const int score = aa[k]*(2*bb[k]+ab[k]) + bb[k]*(2*aa[k]+ab[k]);
            if (score > best) {
                out.sites[i] = k;
                best = score;
            }
        }
        if (out.sites[i] < lo || out.sites[i] >= hi)
            throw std::runtime_error("site order");
    }
    out.sample = int(sample.rows.size());
}
} // namespace th_positions16
