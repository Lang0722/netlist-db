#include "query/old/params/budget.h"

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace spice::query::old {

namespace {

constexpr std::size_t kStack = std::size_t{64} << 20;

#ifdef _WIN32
unsigned __stdcall run(void* work) {
    (*static_cast<const std::function<void()>*>(work))();
    return 0;
}
#else
void* run(void* work) {
    (*static_cast<const std::function<void()>*>(work))();
    return nullptr;
}
#endif

} // namespace

bool Budget::take_eval() {
    ++evals_;
    step(1);
    return evals_ <= kMaxEvals;
}

bool Budget::sticky_over(std::size_t n) {
    step(n);
    sticky_visits_ += n;
    return sticky_visits_ > kMaxSticky;
}

bool on_big_stack(const std::function<void()>& work) {
    void* argument = const_cast<std::function<void()>*>(&work);
#ifdef _WIN32
    // the size is a reservation: the pages are committed as they are used
    uintptr_t thread = _beginthreadex(nullptr, static_cast<unsigned>(kStack), run, argument,
                                      STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread == 0) return false;
    WaitForSingleObject(reinterpret_cast<HANDLE>(thread), INFINITE);
    CloseHandle(reinterpret_cast<HANDLE>(thread));
    return true;
#else
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0) return false;
    pthread_t thread;
    bool started = pthread_attr_setstacksize(&attributes, kStack) == 0 &&
                   pthread_create(&thread, &attributes, run, argument) == 0;
    pthread_attr_destroy(&attributes);
    if (!started) return false;
    pthread_join(thread, nullptr);
    return true;
#endif
}

bool query_on_big_stack(const std::function<bool()>& query, QueryError& error) {
    bool answered = false;
    if (!on_big_stack([&] { answered = query(); })) {
        return bad_argument(error, "cannot start the thread that resolves parameters");
    }
    return answered;
}

} // namespace spice::query::old
