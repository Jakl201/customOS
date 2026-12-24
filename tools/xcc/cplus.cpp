// What C++ needs from the system, used by a program that tools/xevcc.py has compiled. Every line of output but the last one names something that is wrong.
#include <algorithm>
#include <any>
#include <atomic>
#include <barrier>
#include <bitset>
#include <charconv>
#include <chrono>
#include <cmath>
#include <complex>
#include <condition_variable>
#include <coroutine>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <future>
#include <iomanip>
#include <iostream>
#include <list>
#include <locale>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <new>
#include <numeric>
#include <optional>
#include <print>
#include <random>
#include <ranges>
#include <regex>
#include <semaphore>
#include <set>
#include <shared_mutex>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <typeinfo>
#include <unordered_map>
#include <variant>
#include <vector>
#include <csignal>
#include <cxxabi.h>
#include <unwind.h>

static std::atomic<int> checks, failed;
static void check(bool ok, const char *what, int line) { ++checks; if (!ok) { ++failed; std::printf("line %d is wrong: %s\n", line, what); } }
#define CHECK(...) check(bool(__VA_ARGS__), #__VA_ARGS__, __LINE__)
using namespace std::literals;
namespace fs = std::filesystem;

// ---- objects that are there before main and after it
static std::string history;
struct Early { char c; explicit Early(char c) : c(c) { history += c; } ~Early() { if (std::getenv("SHOW_END")) std::printf("%c", c); } };
static Early a('a'), b('b');
struct Counted { static inline int alive = 0; int v = 0; Counted() { ++alive; } Counted(const Counted &o) : v(o.v) { ++alive; } ~Counted() { --alive; } };

// ---- exceptions
struct Base { virtual ~Base() = default; virtual int id() const { return 1; } };
struct Side { virtual ~Side() = default; int s = 7; };
struct Derived : Side, Base { int id() const override { return 2; } };
[[gnu::noinline]] static int down(int n) { Counted c; c.v = n; if (!n) throw Derived(); return down(n - 1) + c.v; }
struct Bad { Counted c; Bad() { throw 5; } };
[[gnu::noinline]] static void exceptions() {
    int got = 0;
    try { down(100); } catch (const Base &x) { got = x.id(); }
    CHECK(got == 2 && Counted::alive == 0);
    try { try { throw std::out_of_range("far"); } catch (std::logic_error &) { throw; } } catch (const std::exception &e) { got = !std::strcmp(e.what(), "far"); }
    CHECK(got == 1);
    try { delete new Bad; got = 0; } catch (int v) { got = v; }
    CHECK(got == 5 && Counted::alive == 0);
    try { try { throw std::runtime_error("inner"); } catch (...) { std::throw_with_nested(std::logic_error("outer")); } }
    catch (const std::exception &e) { try { std::rethrow_if_nested(e); } catch (const std::exception &i) { CHECK(e.what() == "outer"s && i.what() == "inner"s); } }
    CHECK(std::uncaught_exceptions() == 0 && !std::current_exception());
    std::exception_ptr p;
    try { throw "text"; } catch (...) { p = std::current_exception(); }
    std::thread([p] { try { std::rethrow_exception(p); } catch (const char *t) { CHECK(t == "text"sv); } }).join();
    try { (void)std::vector<int>().at(3); CHECK(false); } catch (const std::out_of_range &) { CHECK(true); }
    try { (void)dynamic_cast<Derived &>(static_cast<Base &>(*std::make_unique<Base>())); CHECK(false); } catch (const std::bad_cast &) { CHECK(true); }
    try { std::string s(size_t(1) << 60, 'x'); __asm__ volatile("" :: "r"(s.data()) : "memory"); CHECK(false); } catch (const std::bad_alloc &) { CHECK(true); } catch (const std::length_error &) { CHECK(true); }
    try { std::function<void()>()(); CHECK(false); } catch (const std::bad_function_call &) { CHECK(true); }
    struct Unwound { int &n; ~Unwound() { n = std::uncaught_exceptions(); } };
    int during = 0;
    try { Unwound u{during}; throw 1; } catch (int) {}
    CHECK(during == 1);
    std::unique_ptr<Base> o = std::make_unique<Derived>();
    CHECK(dynamic_cast<Side *>(o.get()) && dynamic_cast<Side *>(o.get())->s == 7);
    int status = 0;
    std::unique_ptr<char, void (*)(void *)> name(abi::__cxa_demangle(typeid(Derived).name(), nullptr, nullptr, &status), std::free);
    CHECK(!status && name.get() == "Derived"sv);
    int frames = 0;
    _Unwind_Backtrace([](_Unwind_Context *, void *n) { ++*static_cast<int *>(n); return _URC_NO_REASON; }, &frames);
    CHECK(frames >= 2);
}

// ---- threads
static std::atomic<int> ended;
struct Local { int id = 0; ~Local() { ended += id; } };
static thread_local Local local;
static void threads() {
    std::vector<std::thread> t;
    std::mutex m;
    long sum = 0;
    std::map<std::thread::id, int> ids;
    for (int i = 1; i <= 16; i++) t.emplace_back([&, i] {
        local.id = i;
        for (int k = 0; k < 2000; k++) { std::lock_guard g(m); sum += k; }
        try { throw i; } catch (int v) { std::lock_guard g(m); ids[std::this_thread::get_id()] = v; } // every thread has exceptions of its own
    });
    for (auto &x : t) x.join();
    CHECK(sum == 16 * 1999000L && ids.size() == 16 && ended == 136);
    std::vector<std::future<double>> f;
    for (int i = 0; i < 8; i++) f.push_back(std::async(std::launch::async, [i] { double s = 0; for (int k = 1; k < 100000; k++) s += 1.0 / k / (i + 1); return s; }));
    double all = 0;
    for (auto &x : f) all += x.get();
    CHECK(std::abs(all - 32.859) < 0.01);
    std::promise<int> p;
    auto broken = std::async(std::launch::async, []() -> int { throw std::runtime_error("from there"); });
    try { (void)broken.get(); CHECK(false); } catch (const std::runtime_error &e) { CHECK(e.what() == "from there"sv); }
    std::condition_variable cv;
    std::unique_lock l(m);
    auto before = std::chrono::steady_clock::now();
    CHECK(!cv.wait_for(l, 30ms, [] { return false; }));
    auto took = std::chrono::steady_clock::now() - before;
    CHECK(took >= 30ms && took < 2s);
    l.unlock();
    std::counting_semaphore<8> s(0);
    std::barrier meet(5);
    std::atomic<int> through{0};
    std::vector<std::jthread> j;
    for (int i = 0; i < 4; i++) j.emplace_back([&] { s.acquire(); ++through; meet.arrive_and_wait(); });
    CHECK(!s.try_acquire_for(1ms) && through == 0);
    s.release(4);
    meet.arrive_and_wait();
    CHECK(through == 4);
    j.clear();
    std::jthread stop([&](std::stop_token k) { std::mutex own; std::condition_variable_any c; std::unique_lock o(own); c.wait(o, k, [] { return false; }); ++through; });
    stop.request_stop();
    stop.join();
    CHECK(through == 5);
    std::shared_mutex r;
    { std::shared_lock x(r), y(r); CHECK(!r.try_lock()); }
    CHECK(r.try_lock()); r.unlock();
    std::once_flag once;
    int n = 0;
    try { std::call_once(once, [] { throw 1; }); } catch (int) {}
    for (int i = 0; i < 3; i++) std::call_once(once, [&] { n++; });
    CHECK(n == 1);
    struct Three { int a, b, c; bool operator==(const Three &) const = default; };
    std::atomic<Three> big(Three{1, 2, 3});
    Three want{1, 2, 3};
    CHECK(big.compare_exchange_strong(want, {4, 5, 6}) && big.load() == Three{4, 5, 6} && !big.is_lock_free());
    auto shared = std::make_shared<int>(3);
    std::weak_ptr<int> w = shared;
    shared.reset();
    CHECK(w.expired());
    CHECK(std::thread::hardware_concurrency() >= 1);
}

// ---- text, numbers, places
static void text() {
    std::ostringstream o;
    o << std::hex << 255 << ' ' << std::setw(6) << std::setfill('*') << std::dec << -42 << ' ' << std::fixed << std::setprecision(3) << 3.14159 << ' ' << std::boolalpha << true << ' ' << std::scientific << 12345.678 << ' ' << std::hexfloat << 1.5;
    CHECK(o.str() == "ff ***-42 3.142 true 1.235e+04 0x1.8p+0");
    std::istringstream i("12 3.5 word 0x1f nonsense");
    int n = 0, h = 0; double d = 0; std::string s;
    i >> n >> d >> s >> std::hex >> h;
    CHECK(n == 12 && d == 3.5 && s == "word" && h == 31 && !(i >> n) && i.fail());
    CHECK(std::format("{:>8.3f}|{:<5}|{:^7}|{:#x}|{:+}|{}", 2.0 / 3, "ab", "mid", 255, 7, true) == "   0.667|ab   |  mid  |0xff|+7|true");
    CHECK(std::format("{:%Y-%m-%d %H:%M}", std::chrono::sys_days{2024y / 2 / 29} + 13h + 5min) == "2024-02-29 13:05");
    CHECK(std::format("{:*^9}", "\u00e4\u4e16") == "***\u00e4\u4e16***"); // two places on the screen for the second one
    CHECK(std::format("{}", std::vector{1, 2, 3}) == "[1, 2, 3]" && std::format(L"{:04}", 42) == L"0042");
    try { (void)std::vformat("{:d}", std::make_format_args("x")); CHECK(false); } catch (const std::format_error &) { CHECK(true); }
    char buf[64];
    auto r = std::to_chars(buf, buf + 64, 0.1);
    CHECK(std::string_view(buf, r.ptr) == "0.1");
    r = std::to_chars(buf, buf + 64, 1e300 / 3, std::chars_format::fixed, 2);
    CHECK(r.ec == std::errc::value_too_large);
    double back = 0; float little = 0;
    std::string t = "6.02214076e23,1.17549435e-38";
    auto q = std::from_chars(t.data(), t.data() + t.size(), back);
    CHECK(back == 6.02214076e23 && *q.ptr == ',' && std::from_chars(q.ptr + 1, t.data() + t.size(), little).ec == std::errc() && little == 1.17549435e-38f);
    CHECK(std::stod("2.5e3") == 2500 && std::stoll("-9000000000") == -9000000000 && std::to_string(1.5) == "1.500000");
    try { (void)std::stoi("99999999999"); CHECK(false); } catch (const std::out_of_range &) { CHECK(true); }
    std::smatch m;
    std::string mail = "write to ann.lee@example.org today";
    CHECK(std::regex_search(mail, m, std::regex(R"((\w+)\.(\w+)@([a-z]+)\.org)")) && m[1] == "ann" && m[3] == "example");
    CHECK(std::regex_replace("a1b22c"s, std::regex("[0-9]+"), "<$&>") == "a<1>b<22>c" && std::regex_match("Straße", std::regex("[[:alpha:]]+.*")));
    std::wostringstream w;
    w << L"wide " << 12 << L" \u4e16";
    CHECK(w.str() == L"wide 12 \u4e16");
    std::locale c = std::locale::classic();
    CHECK(std::isalpha('x', c) && std::towupper(L'\u00e4') == L'\u00c4' && std::use_facet<std::numpunct<char>>(c).decimal_point() == '.');
    struct Comma : std::numpunct<char> { char do_decimal_point() const override { return ','; } char do_thousands_sep() const override { return '.'; } std::string do_grouping() const override { return "\3"; } };
    o.str(""); o.clear(); o.unsetf(std::ios::floatfield); o << std::dec << std::setprecision(8);
    o.imbue(std::locale(c, new Comma)); o << 1234567 << ' ' << 1234.5;
    CHECK(o.str() == "1.234.567 1.234,5");
    try { std::locale("de_DE.UTF-8"); CHECK(false); } catch (const std::runtime_error &) { CHECK(true); } // there is only one
    __int128 big = 1; for (int k = 0; k < 30; k++) big *= 10;
    volatile __int128 v = big, one = 7;
    CHECK(__int128(v / one) * 7 + v % one == big && (long long)(v / 1000000000000000000) == 1000000000000 && double(v) == 1e30 && (unsigned __int128)(1e30 + 0.0) == (unsigned __int128)1e30 && -v / one == -(v / one));
    CHECK(std::format("{}", big) == "1000000000000000000000000000000");
    CHECK(std::abs(std::exp(std::complex<double>(0, 3.141592653589793)) + 1.0) < 1e-15 && std::lgamma(10.0) > 12.8 && std::hypot(2.0, 3.0, 6.0) == 7 && std::erf(0.0) == 0);
}

static void files() {
    fs::path d = fs::temp_directory_path() / std::format("cplus{}", std::random_device{}());
    CHECK(fs::create_directories(d / "one/two") && fs::is_directory(d / "one"));
    { std::ofstream f(d / "one/a.txt"); f << "first\nsecond " << 2 << '\n'; CHECK(f.good()); }
    { std::ofstream f(d / "one/a.txt", std::ios::app); f << "third"; }
    std::ifstream f(d / "one/a.txt");
    std::vector<std::string> lines;
    for (std::string l; std::getline(f, l);) lines.push_back(l);
    CHECK((lines == std::vector{"first"s, "second 2"s, "third"s}) && f.eof());
    f.clear(); f.seekg(6); std::string w; f >> w; CHECK(w == "second" && f.tellg() == 12);
    CHECK(fs::file_size(d / "one/a.txt") == 20);
    { std::fstream x(d / "one/a.txt"); x.seekp(0); x << "FIRST"; x.seekg(0); std::getline(x, w); CHECK(w == "FIRST"); }
    fs::copy(d / "one", d / "copy", fs::copy_options::recursive);
    fs::rename(d / "copy/a.txt", d / "copy/b.txt");
    std::set<std::string> found;
    for (auto &e : fs::recursive_directory_iterator(d)) found.insert(fs::relative(e.path(), d).string() + (e.is_directory() ? "/" : ""));
    CHECK((found == std::set{"copy/"s, "copy/b.txt"s, "copy/two/"s, "one/"s, "one/a.txt"s, "one/two/"s}));
    auto then = std::chrono::file_clock::from_sys(std::chrono::sys_days{2001y / 9 / 9} + 1h + 46min + 40s);
    fs::last_write_time(d / "one/a.txt", then);
    CHECK(fs::last_write_time(d / "one/a.txt") == then && std::chrono::system_clock::to_time_t(std::chrono::file_clock::to_sys(then)) == 1000000000);
    fs::last_write_time(d / "one", then);
    CHECK(fs::last_write_time(d / "one") == then);
    CHECK(std::chrono::abs(fs::last_write_time(d / "copy/b.txt") - std::chrono::file_clock::now()) < 60s);
    fs::permissions(d / "one/a.txt", fs::perms::owner_write, fs::perm_options::remove);
    CHECK((fs::status(d / "one/a.txt").permissions() & fs::perms::owner_write) == fs::perms::none);
    fs::resize_file(d / "copy/b.txt", 5);
    CHECK(fs::file_size(d / "copy/b.txt") == 5 && fs::space(d).capacity > fs::space(d).available && fs::equivalent(d / "one/../one/two", d / "one/two"));
    std::error_code e;
    CHECK(!fs::remove(d, e) && e == std::errc::directory_not_empty && e.message() == std::strerror(ENOTEMPTY));
    CHECK(!fs::exists(d / "none") && !fs::create_directory(d / "no/way", e) && e == std::errc::no_such_file_or_directory);
    try { (void)fs::file_size(d / "none"); CHECK(false); } catch (const fs::filesystem_error &x) { CHECK(x.path1() == d / "none"); }
    CHECK(fs::remove_all(d) == 7 && !fs::exists(d));
    CHECK(fs::path("/a/b/../c.tar.gz").lexically_normal() == "/a/c.tar.gz" && fs::path("x/y.txt").stem() == "y" && fs::current_path().is_absolute());
}

// ---- the rest: every part once
template <class T> struct Generator {
    struct promise_type { T v; Generator get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; } std::suspend_always initial_suspend() { return {}; } std::suspend_always final_suspend() noexcept { return {}; } std::suspend_always yield_value(T x) { v = x; return {}; } void return_void() {} void unhandled_exception() { throw; } };
    std::coroutine_handle<promise_type> h;
    ~Generator() { h.destroy(); }
};
static Generator<int> squares(int n) { for (int i = 1; i <= n; i++) co_yield i * i; throw std::runtime_error("no more"); }
struct alignas(256) Wide { char c[256]; };
static void rest() {
    CHECK(history == "ab"); // in their order, before main
    std::vector<int> v(50000);
    std::iota(v.begin(), v.end(), 0);
    std::mt19937 g(5489);
    std::ranges::shuffle(v, g);
    std::ranges::sort(v, std::greater{});
    CHECK(v[0] == 49999 && std::ranges::is_sorted(v, std::greater{}));
    std::mt19937_64 g64; g64.discard(9999); CHECK(g64() == 9981545732273789042ull);
    auto even = v | std::views::filter([](int x) { return x % 2 == 0; }) | std::views::transform([](int x) { return x / 2; }) | std::views::take(3);
    CHECK((std::ranges::to<std::vector>(even) == std::vector{24999, 24998, 24997}));
    std::unordered_map<std::string, int> h;
    for (int i = 0; i < 20000; i++) h[std::to_string(i)] = i;
    CHECK(h.size() == 20000 && h.at("777") == 777);
    std::variant<int, std::string> x = "s"s;
    CHECK(std::visit([](auto &y) { return sizeof y; }, x) == sizeof(std::string));
    try { (void)std::get<int>(x); CHECK(false); } catch (const std::bad_variant_access &) { CHECK(true); }
    std::any y = 5; CHECK(std::any_cast<int>(y) == 5);
    std::expected<int, std::string> z = std::unexpected("why"s); CHECK(!z && z.error() == "why");
    int sum = 0;
    { auto q = squares(4); try { for (;;) { q.h.resume(); if (q.h.done()) break; sum += q.h.promise().v; } } catch (const std::runtime_error &) { sum += 100; } }
    CHECK(sum == 130);
    auto w = std::make_unique<Wide[]>(3); CHECK(!(reinterpret_cast<std::uintptr_t>(w.get()) % 256));
    { volatile double r = 3, m = 4; std::complex<double> z(r, m), w = z * z, q = w / z, big(1e300 * r, 1e300 * m), inf(INFINITY, NAN); std::complex<float> f{float(r), float(m)}, g = f / f * f; /* volatile: calculated while the program runs */
      CHECK(w == std::complex<double>(-7, 24) && q == z && big / big == 1.0 && g == f); CHECK(std::isinf((inf * z).real()) && z / inf == 0.0 && std::isinf(std::abs(z / std::complex<double>(r - 3, 0)))); }
    char *no = new (std::nothrow) char[size_t(1) << 50]; __asm__ volatile("" : "+r"(no)); CHECK(!no);
    std::pmr::monotonic_buffer_resource pool; std::pmr::vector<std::pmr::string> pv(&pool); for (int i = 0; i < 100; i++) pv.emplace_back("a string that is longer than the short ones"); CHECK(pv.size() == 100);
    CHECK(std::bitset<70>("1011").count() == 3 && std::gcd(48, 36) == 12);
    auto t1 = std::chrono::system_clock::now(); auto t2 = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(20ms);
    auto d1 = std::chrono::system_clock::now() - t1; auto d2 = std::chrono::steady_clock::now() - t2;
    CHECK(d2 >= 20ms && std::chrono::abs(d1 - d2) < 10ms && t1.time_since_epoch() % 1s != 0s); // the clock of the day is as fine as the other one
    static int order; order = 0;
    struct Second { ~Second() { order = order * 10 + 2; } }; struct First { ~First() { order = order * 10 + 1; } };
    std::thread([] { thread_local Second s2; thread_local First s1; (void)&s2; (void)&s1; }).join();
    CHECK(order == 12); // the last one first
}

int main(int argc, char **argv) {
    if (argc > 1 && argv[1] == "terminate"sv) { std::set_terminate([] { std::puts("the last function"); std::fflush(stdout); std::abort(); }); throw 1; }
    if (argc > 1 && argv[1] == "uncaught"sv) throw std::runtime_error("nobody wants it");
    if (argc > 1 && argv[1] == "noexcept"sv) { []() noexcept { down(3); }(); }
    if (argc > 1 && argv[1] == "input"sv) { long s = 0; for (long n; std::cin >> n;) s += n; std::cout << "sum " << s << '\n'; std::cerr << "done\n"; std::wcout << L"\u00e4\u4e16\n"; std::println("{} {}", "last", 1); return 0; }
    exceptions(); threads(); text(); files(); rest();
    std::printf("cplus: %d checks, %d failed\n", checks.load(), failed.load());
    return failed != 0;
}
