#pragma once

#include <array>
#include <cmath>
#include <complex>
#include <cstring>
#include <optional>
#include "../ThirdParty/signalsmith-linear/fft.h"

namespace APEX::Restoration {

// Fixed split-complex transform for SimpleRealFFT's 512-point windows.
// Use the same 2, 8, 32, 128, 512 stages and rounded roots as the
// portable transform. Each SIMD lane owns a separate butterfly.
class LiteSpectralFFT {
    using Four = float __attribute__((vector_size(16)));
    struct Group { Four re, im; };
    struct Roots { Group b, c, d; };
    static Four load(const float* p) noexcept {
        Four v;
        std::memcpy(&v,p,sizeof v);
        return v;
    }
    static void store(float* p, Four v) noexcept { std::memcpy(p,&v,sizeof v); }
    static Four splat(float x) noexcept { return Four{x,x,x,x}; }
    static std::complex<float> root(int k) noexcept {
        return std::polar(1.f,static_cast<float>(-2 * M_PI * k / 512));
    }
    static Group broadcast(int k) noexcept {
        const auto w=root(k);
        return {splat(w.real()),splat(w.imag())};
    }
    template<bool inverse>
    static Group multiply(Group x, Group w) noexcept {
        if constexpr(inverse)
            return {x.re*w.re+x.im*w.im, x.im*w.re-x.re*w.im};
        else
            return {x.re*w.re-x.im*w.im, x.im*w.re+x.re*w.im};
    }
    // The final stage groups consecutive frequencies into lanes.
    static void transpose(Four& a, Four& b, Four& c, Four& d) noexcept {
        const Four ab=__builtin_shufflevector(a,b,0,4,1,5);
        const Four cd=__builtin_shufflevector(c,d,0,4,1,5);
        const Four ef=__builtin_shufflevector(a,b,2,6,3,7);
        const Four gh=__builtin_shufflevector(c,d,2,6,3,7);
        a=__builtin_shufflevector(ab,cd,0,1,4,5);
        b=__builtin_shufflevector(ab,cd,2,3,6,7);
        c=__builtin_shufflevector(ef,gh,0,1,4,5);
        d=__builtin_shufflevector(ef,gh,2,3,6,7);
    }
    template<bool inverse,int stride>
    static void stage(const float* re,const float* im,float* outR,float* outI,const Roots* tw) noexcept {
        for(int j=0;j<128;j+=4) {
            const int offset=(j/stride)*4*stride+j%stride;
            constexpr int step=stride==1?4:stride;
            auto read=[&](int n) -> Group {
                return {load(re+offset+n*step),load(im+offset+n*step)};
            };
            auto a=read(0),b=read(1),c=read(2),d=read(3);
            if constexpr(stride==1) {
                transpose(a.re,b.re,c.re,d.re);
                transpose(a.im,b.im,c.im,d.im);
            }
            const auto& w=tw[stride==1?j/4:(j/stride)*(stride/4)];
            b=multiply<inverse>(b,w.b);
            c=multiply<inverse>(c,w.c);
            d=multiply<inverse>(d,w.d);
            const Group p{a.re+c.re,a.im+c.im}, q{a.re-c.re,a.im-c.im};
            const Group u{b.re+d.re,b.im+d.im};
            const Group v=inverse?Group{b.re-d.re,b.im-d.im}:Group{d.re-b.re,d.im-b.im};
            store(outR+j,p.re+u.re);           store(outI+j,p.im+u.im);
            store(outR+j+128,q.re+(-v.im));    store(outI+j+128,q.im+v.re);
            store(outR+j+256,p.re-u.re);       store(outI+j+256,p.im-u.im);
            store(outR+j+384,q.re-(-v.im));    store(outI+j+384,q.im-v.re);
        }
    }
    template<bool inverse>
    void run(const float* re,const float* im,float* outR,float* outI) noexcept {
        for(int i=0;i<256;i+=4) {
            const Four a=load(re+i), b=load(re+i+256);
            const Four c=load(im+i), d=load(im+i+256);
            store(outR+i,a+b); store(outR+i+256,a-b);
            store(outI+i,c+d); store(outI+i+256,c-d);
        }
        stage<inverse,64>(outR,outI,tmpR,tmpI,roots.data());
        stage<inverse,16>(tmpR,tmpI,outR,outI,roots.data());
        stage<inverse,4>(outR,outI,tmpR,tmpI,roots.data());
        stage<inverse,1>(tmpR,tmpI,outR,outI,packed.data());
    }

    // Each earlier stage uses a subset of the stride-four roots.
    std::array<Roots,32> roots{}, packed{};
    float tmpR[512]{},tmpI[512]{};
    // Different targets can fuse different multiply/add pairs. Check
    // both directions using the actual compiled kernels before playback.
    using Portable = signalsmith::linear::Pow2FFT<float>;
    std::optional<Portable> portable;
    bool matchesPortable() noexcept {
        float re[512], im[512], a[512], b[512], c[512], d[512];
        unsigned seed=7812;
        auto sample=[&]() {
            seed=1664525u*seed+1013904223u;
            return (int(seed&65535u)-32222)*1.e-6f;
        };
        for(int k=0;k<512;++k) {re[k]=sample();im[k]=sample();}
        portable->fft(re,im,a,b);
        run<false>(re,im,c,d);
        if(std::memcmp(a,c,sizeof a) || std::memcmp(b,d,sizeof b)) return false;
        portable->ifft(re,im,a,b);
        run<true>(re,im,c,d);
        return !std::memcmp(a,c,sizeof a) && !std::memcmp(b,d,sizeof b);
    }
public:
    static constexpr bool prefersSplit=true;
    void resize(size_t n) {
        portable.emplace(n);
        if(n!=512) return;
        for(int i=0;i<32;++i) {
            roots[i]={broadcast(4*i),broadcast(8*i),broadcast(12*i)};
            for(int j=0;j<4;++j) {
                const int k=4*i+j;
                auto put=[j](Group& g,int idx) {
                    const auto z=root(idx); g.re[j]=z.real(); g.im[j]=z.imag();
                };
                put(packed[i].b,k);put(packed[i].c,2*k);put(packed[i].d,3*k);
            }
        }
        if(matchesPortable()) portable.reset();
    }
    void fft(const float* r,const float* i,float* a,float* b) noexcept {
        if(portable) portable->fft(r,i,a,b);
        else run<false>(r,i,a,b);
    }
    void ifft(const float* r,const float* i,float* a,float* b) noexcept {
        if(portable) portable->ifft(r,i,a,b);
        else run<true>(r,i,a,b);
    }
};
}
