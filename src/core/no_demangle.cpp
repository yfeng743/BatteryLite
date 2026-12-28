#include <cstdlib>

// 覆盖 libstdc++ 默认的 __verbose_terminate_handler（该默认实现会静态链接 ~56 KB 的
// cp-demangle.o C++ 符号还原器与大量异常字符串），项目禁用异常后直接 abort 即可。
namespace __gnu_cxx {
void __verbose_terminate_handler() {
    std::abort();
}
} // namespace __gnu_cxx
