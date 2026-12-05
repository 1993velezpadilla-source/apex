#pragma once

#include "ParametricEQLinearPhase.h"
#include <algorithm>

namespace APEX::ParametricEQ
{
// Experimental opt-in primitive. Build plans off the audio thread; caller owns
// their immutable lifetime until all bound states stop processing. Binding
// resets history; no allocation, plan preparation or ownership transfer here.
// The existing direct FIR remains the production implementation.
using C = std::complex<double>;
template<int P> struct CompactFirPlan {
 static_assert(P == 64 || P == 128, "Unsupported partition size");
 static constexpr int N=2*P,K=(kLinearPhaseKernelLength-P+P-1)/P;
 using Frame=std::array<C,N>;
 using Half=std::array<C,P+1>;
 std::array<Half,K> h{};
 std::array<C,N/2> w{};
 std::array<double,P> head{};
 void fft(Frame& a,bool inv) const noexcept {
  for(int i=1,j=0;i<N;++i){int b=N>>1;for(;j&b;b>>=1)j^=b;j^=b;if(i<j)std::swap(a[i],a[j]);}
  for(int len=2;len<=N;len*=2)for(int base=0;base<N;base+=len)for(int j=0;j<len/2;++j){C v=a[base+j+len/2]*(inv?std::conj(w[j*N/len]):w[j*N/len]),u=a[base+j];a[base+j]=u+v;a[base+j+len/2]=u-v;}
  if(inv)for(auto& v:a)v/=N;
 }
 explicit CompactFirPlan(const double* kernel){
  for(int i=0;i<N/2;++i)w[i]=std::polar(1.0,-2*kPi*i/N);
  for(int i=0;i<P;++i)head[i]=kernel[i];
  for(int k=0;k<K;++k){Frame full{};for(int i=0;i<P;++i){int j=P+k*P+i;full[i]=j<kLinearPhaseKernelLength?kernel[j]:0.0;}fft(full,false);std::copy_n(full.begin(),P+1,h[k].begin());}
 }
};
template<int P> class CompactFirState {
 using Plan=CompactFirPlan<P>;using Frame=typename Plan::Frame;
 const Plan* plan=nullptr;
 std::array<typename Plan::Half,Plan::K> x{};
 std::array<double,P> delay{},block{},tail{},overlap{};
 int pos=0,ring=0;
 void finish() noexcept{
  Frame full{};for(int i=0;i<P;++i)full[i]=block[i];plan->fft(full,false);std::copy_n(full.begin(),P+1,x[ring].begin());
  Frame sum{};for(int k=0;k<Plan::K;++k){const auto& v=x[(ring+Plan::K-k)%Plan::K];for(int i=0;i<=P;++i)sum[i]+=plan->h[k][i]*v[i];}
  sum[0]=C(sum[0].real(),0);sum[P]=C(sum[P].real(),0);for(int i=1;i<P;++i)sum[Plan::N-i]=std::conj(sum[i]);
  plan->fft(sum,true);
  for(int i=0;i<P;++i){tail[i]=sum[i].real()+overlap[i];overlap[i]=sum[i+P].real();}
  ring=(ring+1)%Plan::K;
 }
public:
 void bind(const Plan& p) noexcept{plan=&p;for(auto& a:x)a.fill({});delay.fill(0);block.fill(0);tail.fill(0);overlap.fill(0);pos=ring=0;}
 void process(float* a,int n) noexcept{
  if (a == nullptr || n <= 0 || plan == nullptr) return;
  for(int i=0;i<n;++i){double v=std::isfinite(a[i])?a[i]:0.0;delay[pos]=block[pos]=v;double y=tail[pos];for(int j=0;j<P;++j)y+=plan->head[j]*delay[(pos-j+P)&(P-1)];a[i]=std::isfinite(y)?static_cast<float>(y):0.0f;if(++pos==P){finish();pos=0;}}
 }
};

} // namespace APEX::ParametricEQ
