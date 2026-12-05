#include "PlaylistRecoveryAdmissionPrototype.h"
#include <cstdlib>
#include <thread>
using namespace playlist_recovery_prototype;
static void require(bool ok) { if(!ok) std::abort(); }
int main()
{
    Admission a;
    Identity id{1,2,3,4,5,6};
    require(!a.acquire(id));
    require(a.begin());
    require(!a.begin());
    require(!a.acquire(id));
    a.publish(id);
    require(a.acquire(id));
    require(!a.acquire(id));
    require(!a.begin());
    a.release();
    require(!a.acquire(id));
    for(int i=0;i<6;++i)
    {
        auto stale=id;
        switch(i) {
            case 0: ++stale.clip; break;
            case 1: ++stale.position; break;
            case 2: ++stale.revision; break;
            case 3: ++stale.epoch; break;
            case 4: ++stale.parameters; break;
            case 5: ++stale.generation; break;
        }
        require(a.begin()); a.publish(stale);
        require(!a.acquire(id)); require(!a.acquire(stale));
    }
    constexpr unsigned count=100000;
    std::thread producer([&] {
        for(unsigned i=0;i<count;++i) {
            while(!a.begin()) std::this_thread::yield();
            auto next=id; next.generation=i; a.publish(next);
        }
    });
    for(unsigned i=0;i<count;++i) {
        auto next=id; next.generation=i;
        while(!a.acquire(next)) std::this_thread::yield();
        require(!a.begin()); a.release();
    }
    producer.join();
}
