# Project Overall
An order matching engine built using C++, focus heavily on performance optimization.

# Requirement 
Input of the engine is a list of orders that are streamed via a TCP connection.
The engine need to output:
- L2 order book data change via UDP multicast (for order book construction)
- Matched order via another TCP connection (for post trade / notification systems)

Order schema:
- order_id
- timestamp
- instrument_id
- price
- quantity
- side (BUY/SELL)
- action (CREATE/MODIFY/CANCEL)
- type (LIMIT/MARKET)

Limit order needs to be matched ordered by price, and the order it arrives the server.

# Non-functional requirement
- Zero dynamic allocation on the hot path
- Lock free concurrency
- Cache line optimization
- Thread affinity

# Project Design & Implementation  
## High Level Design 
To avoid any steps to be bottlenecked by others, split the stream consumer, engine, and publishers to different.
```mermaid
flowchart TD
      Input -- tcp packet --> TCPStreamConsumer[TCP stream consumer]
      TCPStreamConsumer -- Order SPSC --> MatcherEngine[Matcher engine]
      MatcherEngine -- L2 Data SPSC --> L2DataPublisher
      L2DataPublisher -- UDP multicast --> Output
      MatcherEngine -- MatchedOrder SPSC --> MatchedOrderPublisher
      MatchedOrderPublisher -- UDP multicast --> Output
```

Each of threads needs to use a while (true) loop to check if there are available data to proceed, to ensure no thread sleep + context switch overhead happen

## Project setup
Using Cmake for project setup + C++26, to ultilize the latest features of C++.
```
root 
├──src
│  ├─OrderMatcher.cpp
│  └─CmakeLists.txt
├──include
│  └─OrderMatcher.hpp
├──tests
│  ├─OrderMatcherTest.cpp
│  └─CmakeLists.txt
├──Readme.MD
└──CmakeLists.txt
```

## TCP stream consumer implementation
### The TCP server
The goal of this layer is to create a TCP server that receives orders in bytes.

The first thing come to my mind is to create a TCP server using socket library, straighforward, and high performance!

The server reads the data using recv function, and buffer the data into a Ring Buffer. 

The server initially simply reads chunk of data, and decode to Order object with the assumption that I can guarantee the capacity can be devided by the size of Order object.
Therefore, no boundary handling is made (for example, list 8 bytes in the end of the buffer + first 8 bytes of the buffer are of the same object).
The capacity of the buffer is chosen as 2 ^ 15, to ensure the modulo operations of pointers can be optimized by the compiler.

However, there is a problem in a read path that recv can actually return an incomplete object and we don't know the size of the data need to be isnerted, so a virtual ring buffer using mmap is used to avoid tricky boundary logic

### The Schema problem

## MatcherEngine implementation
### First version (std::map + std::list)
#### Overall design
Order matching rule 
- Limit order match oposite side orders from best price gradually
- Limit orders with the same price, then the order entered the book first matched first
- Modify only change quantity if new qty is smaller and price is the same, otherwise the limit order need to change to newly added

This is the standard version, below are summary of some key design decisions
- Store order_id -> Order for modify/cancel on an std::unoredered_map, produce armotized O(1) for lookup/delete
- Store bids/asks price levels in 2 different std::map, which allow finding best bid/ask in O(1), while insert/erase take O(logN), where N is number of nodes 
- Each price level contains one std::list of Order, to maintain FIFO order match
- Each price level match returns a std::vector of matched orders 

For output, 2 different SPSC are used for L2Data and MatchedOrder
- L2Data is published using UDP broadcast, to allow potential market maker engine, L2Data should also be stored to queried back, but not in this version yet
- MatchedOrder is published by a TCP connection, this is because in the bigger design, this is consumed by another internal service that need to reliably update the order status

#### Profile result 
```
cmake --build build;./build/tests/engine_tests --gtest_filter=OrderMatcherTest.PerformanceTest &
sample $! 5 -f profile-no-reserve.txt
```

```
! : | + 53 std::vector<MatchedOrder>::emplace_back[abi:nqe230107]<unsigned long long&, long long&, bool>(unsigned long long&, long long&, bool&&)::'lambda0'()::operator()[abi:nqe230107]() const  (in engine_tests) + 136  [0x104f7ae1c]  vector.h:1086

! : | 26 std::__try_key_extraction_impl[abi:nqe230107]<unsigned long long, true, std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool>, std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool> std::__tree<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__map_value_compare<unsigned long long, std::pair<unsigned long long const, InstrumentOrderMatcher::PriceLevel>>>::__emplace_unique[abi:nqe230107]<unsigned long long&, InstrumentOrderMatcher::PriceLevel>(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)::'lambda'(unsigned long long const&, unsigned long long&, InstrumentOrderMatcher::PriceLevel&&), std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool> std::__tree<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__map_value_compare<unsigned long long, std::pair<unsigned long long const, InstrumentOrderMatcher::PriceLevel>>>::__emplace_unique[abi:nqe230107]<unsigned long long&, InstrumentOrderMatcher::PriceLevel>(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)::'lambda'(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&), unsigned long long&, InstrumentOrderMatcher::PriceLevel, 0>(std::__priority_tag<1ul>, std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool> std::__tree<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__map_value_compare<unsigned long long, std::pair<unsigned long long const, InstrumentOrderMatcher::PriceLevel>>>::__emplace_unique[abi:nqe230107]<unsigned long long&, InstrumentOrderMatcher::PriceLevel>(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)::'lambda'(unsigned long long const&, unsigned long long&, InstrumentOrderMatcher::PriceLevel&&), std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool> std::__tree<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__map_value_compare<unsigned long long, std::pair<unsigned long long const, InstrumentOrderMatcher::PriceLevel>>>::__emplace_unique[abi:nqe230107]<unsigned long long&, InstrumentOrderMatcher::PriceLevel>(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)::'lambda'(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&), unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)  (in engine_tests) + 104  [0x104f7b238]  try_key_extraction.h:72
! : | + 26 operator new(unsigned long)  (in libc++abi.dylib) + 52  [0x18b8627e8]
! : | +   15 _xzm_xzone_thread_cache_fill_and_malloc  (in libsystem_malloc.dylib) + 120  [0x18b6cf5d0]
! : | +   4 <deduplicated_symbol>  (in libsystem_malloc.dylib) + 212,0,...  [0x18b6c81a8,0x18b6c80d4,...]
! : | +   4 _xzm_xzone_malloc  (in libsystem_malloc.dylib) + 40,8,...  [0x18b6c88e8,0x18b6c88c8,...]
! : | +   2 malloc_type_malloc  (in libsystem_malloc.dylib) + 72,84  [0x18b6bc02c,0x18b6bc038]
! : | +   1 DYLD-STUB$$malloc_type_malloc  (in libc++abi.dylib) + 8  [0x18b862c18]
! : | 18 std::__try_key_extraction_impl[abi:nqe230107]<unsigned long long, true, std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool>, std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool> std::__tree<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__map_value_compare<unsigned long long, std::pair<unsigned long long const, InstrumentOrderMatcher::PriceLevel>>>::__emplace_unique[abi:nqe230107]<unsigned long long&, InstrumentOrderMatcher::PriceLevel>(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)::'lambda'(unsigned long long const&, unsigned long long&, InstrumentOrderMatcher::PriceLevel&&), std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool> std::__tree<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__map_value_compare<unsigned long long, std::pair<unsigned long long const, InstrumentOrderMatcher::PriceLevel>>>::__emplace_unique[abi:nqe230107]<unsigned long long&, InstrumentOrderMatcher::PriceLevel>(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)::'lambda'(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&), unsigned long long&, InstrumentOrderMatcher::PriceLevel, 0>(std::__priority_tag<1ul>, std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool> std::__tree<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__map_value_compare<unsigned long long, std::pair<unsigned long long const, InstrumentOrderMatcher::PriceLevel>>>::__emplace_unique[abi:nqe230107]<unsigned long long&, InstrumentOrderMatcher::PriceLevel>(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)::'lambda'(unsigned long long const&, unsigned long long&, InstrumentOrderMatcher::PriceLevel&&), std::pair<std::__tree_iterator<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__tree_node<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, void*>*, long>, bool> std::__tree<std::__value_type<unsigned long long, InstrumentOrderMatcher::PriceLevel>, std::__map_value_compare<unsigned long long, std::pair<unsigned long long const, InstrumentOrderMatcher::PriceLevel>>>::__emplace_unique[abi:nqe230107]<unsigned long long&, InstrumentOrderMatcher::PriceLevel>(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)::'lambda'(unsigned long long&, InstrumentOrderMatcher::PriceLevel&&), unsigned long long&, InstrumentOrderMatcher::PriceLevel&&)  (in engine_tests) + 216  [0x104f7b2a8]  try_key_extraction.h:72


! : | 131 std::__hash_table<std::__hash_value_type<unsigned long long, std::__list_iterator<Order, void*>>>::__erase_unique[abi:nqe230107]<unsigned long long>(unsigned long long const&)  (in engine_tests) + 232  [0x104f7b3c4]  __hash_table:1945
! : | + 95 _xzm_free  (in libsystem_malloc.dylib) + 232,300,...  [0x18b6c9154,0x18b6c9198,...]
! : | + 12 _xzm_free  (in libsystem_malloc.dylib) + 352  [0x18b6c91cc]
! : | + ! 9 _platform_memset  (in libsystem_platform.dylib) + 208,180  [0x18b8b51c0,0x18b8b51a4]
! : | + ! 2 DYLD-STUB$$_platform_bzero  (in libsystem_malloc.dylib) + 8  [0x18b6e07f4]
! : | + ! 1 __bzero  (in libsystem_platform.dylib) + 0  [0x18b8b5090]
! : | + 10 _free  (in libsystem_malloc.dylib) + 12,96,...  [0x18b6d8c58,0x18b6d8cac,...]
! : | + 6 DYLD-STUB$$operator delete(void*, unsigned long)  (in engine_tests) + 4  [0x104fbb9a8]
! : | + 4 DYLD-STUB$$free  (in libc++abi.dylib) + 8  [0x18b862bd8]
! : | + 2 DYLD-STUB$$operator delete(void*)  (in libc++abi.dylib) + 8  [0x18b862a98]

```

These point to 4 big bottlenecks
- std::unoredered_map allocation
- std::vector allocation
- std::map allocation
- std::list allocation (only 2%, mostly due to the test design not too many orders in the same price level)

There 
### Second version (std::map + std::list, with memory pool)
#### Self-written pool implementation
We will skip unoredered_map first in this version, because unoredered_map requires allocator that can provide multiple nodes. In this version we will try to resolve the other 3 bottlenecks

The approach:
- Push a callback into price level match order that immediately write result to SPSC instead of returning the data to the caller through a vector
- Write a custom object pool that allocate continous memory, init as vector of std::byte 0 to prefault the memory

```
template <size_t chunk_size, size_t capacity>
class BufferMemoryPool {
   public:
    static const size_t CHUNK_SIZE = chunk_size;

    BufferMemoryPool() {
        buffer_ = std::vector<std::byte>(capacity);
        for (int i = 0; i < capacity; i += chunk_size) {
            pool_.push_back(&buffer_[i]);
        }
    }

    void* malloc() {
        if (pool_.empty()) {
            throw std::runtime_error("out of memory");
        }
        auto ret = pool_.back();
        pool_.pop_back();
        return static_cast<void*>(ret);
    }
    void free(void* t) {
        auto p = static_cast<std::byte*>(t);
        pool_.push_back(p);
    }

    std::vector<std::byte> buffer_;
    std::vector<std::byte*> pool_;
};
```

#### Interesting finding on thread memory allocation interaction
Even after applying the memory pool, the result doesn't satisfy me, the p99.9 is much higher than p99. And up to this point there is no more clues. The only bottleneck left in sample file is unoredered_map allocation, traversal. The next step is probably to look for more detailed way of sampling (xcode recommended), and test on linux for a thread pinned setting.

I started look for another hint in the profile result, and it's the memory allocation from test thread when we need to store result of ~50m l2 data and matched order. After some research, I found out that memory free from a thread can actually impact another thread, due to TLB shootdown, malloc/free contetion, or CPU cache data polluted. So the solution is to try reserve the memory of test result before hand.

After the attemp, the P99.9 reduced up to 2 times, which confirm the suspicion.
#### Summary
Up to this point, the P99.9 is in the intented range (targeted 10us, actual 2us). However, the tail latency is sometime up to 10ms. Currently I suspect it due to OS scheduler. To verify this, my next step is look for way to confirm, and test on Linux with a thread pinned setting
Besides that, this can be even further optimized by optimizing the unoredered map with a handwritten hash table structure to use custom memory pool. And I will also try out a flat array implmentation of this orderbook to compare the performance

### Performance monitoring

#### Testcase design 
##### Architecture

4 threads, communicating via SPSC queues:
- Main thread (producer): generates orders, writes to input_order_buffer
- Matcher thread: reads orders, processes them, writes L2 updates and matched orders to output SPSCs
- Result consumer thread: drains L2 and match SPSC buffers into vectors
- Metrics consumer thread: drains latency samples into a vector

##### Workload
30 iterations of "shift mid-price + rebuild book
Each iteration:

1. Pick a random mid-price (between 1M–9M, fixed seed=42)
2. Move the book to the new mid-price by sending aggressive crossing orders that sweep through all resting orders between old and new mid. These are batched
 into chunks of max_single_order_qty=20000 to avoid one huge order. This is the matching phase — orders actually cross and produce MatchedOrder output.
3. Rebuild the book: place book_depth=100K price levels on each side (bid and ask), with 1–9 random orders per level. These are limit orders placed away
 from mid so they never match. This is the insertion-only phase — the bulk of the workload.

##### What's being measured

- The RAII timer wraps addOrder() only — each order gets one latency sample
- Metrics recording starts after warmup (>10K matches), so the initial book-build isn't measured
- ~66M total samples recorded

Key design choice: no matching in the measured hot path

The book is rebuilt with orders that cannot cross (bids below mid, asks above mid). So the measured latency is predominantly map insertion + L2 write — not
matching. Matching only happens during the mid-price shift phase, which is a small fraction of orders.

##### Correctness verification

The test maintains a parallel simulation (using std::multiset for bids/asks) that computes expected L2 updates and expected match results. After the run, it
asserts exact equality on both outputs — so this is a correctness test and a perf test in one.
#### Result
| Metric       | main (baseline) | memory-pool (no reserve) | memory-pool (with reserve) |
  |--------------|----------------:|-------------------------:|---------------------------:|
  | Median       |           356ns |                    198ns |                      147ns |
  | P90          |           459ns |                    250ns |                      250ns |
  | P99          |         1,583ns |                    917ns |                      791ns |
  | P99.9        |         8,334ns |                  7,125ns |                    2,333ns |
  | Max          |             n/a |                    42ms  |                      22ms  |
  | Runtime      |           35.1s |                   36.6s  |                     28.3s  |
  | Samples      |          35.3M* |                   66.4M  |                     66.4M  |

## MatchedOrderPublisher implementation
