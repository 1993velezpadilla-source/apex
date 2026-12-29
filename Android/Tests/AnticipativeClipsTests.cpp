#include "../../My DAW/DAW_Core/Source/SoundEngineCore/AnticipativeClips.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

using namespace DAW::SoundEngine;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "clip read failure %d\n", __LINE__); std::abort(); } } while (false)
int main()
{
    using Audio = std::vector<float>;
    auto pcm = std::make_shared<Audio>(240000);
    for (size_t i=0; i<pcm->size(); ++i)
        (*pcm)[i] = float(int(i*31%301)-150)*0.0034f;
    std::shared_ptr<const Audio> snapshot = pcm;
    auto cache = std::make_unique<AnticipativeClips>();
    AnticipativeClips::Cursor cur;
    PlaybackReadAhead::Source src {1, pcm->data(), pcm->data()+120000, 23, 120000, 105000,
        44100./48000., .724f, -.29f, 15017, 9391, 3, 2, false};
    int comparisons=0, hits=0;
    std::uint64_t block=0;
    auto read = [&](int offset, int n, auto& cursor)
    {
        float l[2048]{}, r[2048]{}, a[2048], b[2048];
        bool ok = cache->read(cursor, ++block, src, snapshot, offset, n, l,r);
        if (!ok) CHECK(PlaybackReadAhead::readDirect(src,offset,n,l,r));
        CHECK(PlaybackReadAhead::readDirect(src,offset,n,a,b));
        CHECK(!std::memcmp(l,a,n*sizeof(float)) && !std::memcmp(r,b,n*sizeof(float)));
        comparisons += 2*n;
        if (ok) ++hits;
        return ok;
    };
    CHECK(!read(0,256,cur));
    CHECK(!read(256,256,cur)); // worker is late
    CHECK(cache->produce());
    CHECK(read(512,256,cur));
    CHECK(!cache->produce());
    for (int i=3; i<=15; ++i) CHECK(read(i*256,256,cur));
    CHECK(!cache->produce()); // never re-render the queued page
    src.gain=.4f;
    CHECK(!read(4096,256,cur));
    CHECK(cache->produce());
    CHECK(read(4352,256,cur));
    ++src.generation;
    CHECK(!read(4608,256,cur));
    cache->invalidate();
    cache->produce();
    CHECK(!read(4864,256,cur));
    for (double ratio : {1.,44100./48000.,48000./44100.})
    for (int n : {32,64,95,128,240,256,512,960,2048})
    {
        src.ratio=ratio;
        cache->invalidate();
        int beginHits=hits;
        for (int i=0;i<src.length;i+=n)
        {
            read(i,std::min<int>(n,src.length-i),cur);
            cache->produce();
        }
        CHECK(hits>beginHits);
    }
    // Seek, change parameters and saturate the pool with different clips
    // while the producer executes asynchronously.
    std::atomic<bool> done{false};
    std::thread producer([&] { while(!done.load()) if (!cache->produce()) std::this_thread::yield(); });
    AnticipativeClips::Cursor cursors[12];
    for (int i=0; i<25000; ++i)
    {
        if (i%157==0) cache->invalidate();
        src.pan = float((i/89)%32)/32;
        src.fadeIn = 500+13*(i/55);
        src.generation=2+i/120;
        read((i/12*256)%100000,256,cursors[i%12]);
    }
    done.store(true);
    producer.join();
    cache->produce();
    CHECK(snapshot.use_count()==2);
    // A release on another thread must not let a queued source disappear.
    std::weak_ptr<const Audio> weak = snapshot;
    cache->invalidate();
    CHECK(!read(4096,256,cur));
    pcm.reset();
    snapshot.reset();
    CHECK(!weak.expired());
    CHECK(cache->produce());
    CHECK(weak.expired());
    std::printf("PASS %d stereo sample values, %d cache hits\n",comparisons,hits);
}
