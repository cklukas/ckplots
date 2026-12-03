// ckplots cplot — synchronous owned text storage accounting
// SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
// SPDX-License-Identifier: MIT
#pragma once
#include <cplot/text_work.hpp>
#include <limits>
#include <algorithm>
#include <charconv>
#include <string_view>
#include <map>
#include <memory>
#include <string>
#include <vector>
namespace cplot {
/// Stateless: only allocation consults the current synchronous sink.
/// Destruction and moves remain valid after the originating scope has ended.
template<class T> struct TextAllocator {
    using value_type=T;
    using is_always_equal=std::true_type;
    using propagate_on_container_move_assignment=std::true_type;
    TextAllocator() noexcept=default;
    template<class U> TextAllocator(const TextAllocator<U>&) noexcept {}
    [[nodiscard]] T* allocate(std::size_t count) {
        if (count>std::numeric_limits<std::size_t>::max()/sizeof(T) ||
            count>std::numeric_limits<std::uint64_t>::max()/sizeof(T)) {
            if (TextWork* accounting=TextWorkScope::current())
                accounting->refuse(TextWorkRefusal::BudgetExceeded);
            throw TextWorkError(TextWorkRefusal::BudgetExceeded);
        }
        text_work_debit(1,static_cast<std::uint64_t>(count)*sizeof(T));
        try { return std::allocator<T>{}.allocate(count); }
        catch (const std::bad_alloc&) {
            if (TextWork* accounting=TextWorkScope::current())
                accounting->refuse(TextWorkRefusal::BudgetExceeded);
            throw;
        }
    }
    void deallocate(T* pointer,std::size_t count) noexcept {
        std::allocator<T>{}.deallocate(pointer,count);
    }
    template<class U> friend bool operator==(TextAllocator,TextAllocator<U>) noexcept {
        return true;
    }
};
struct TextLexicalLess {
    using is_transparent=void;
    template<class Left,class Right> bool operator()(const Left& left,const Right& right) const {
        const std::string_view a(left.data(),left.size()),b(right.data(),right.size());
        const std::size_t n=std::min(a.size(),b.size());
        for (std::size_t i=0;i<n;++i) {
            text_work_debit(1);
            const auto x=static_cast<unsigned char>(a[i]),y=static_cast<unsigned char>(b[i]);
            if (x!=y) return x<y;
        }
        return a.size()<b.size();
    }
};
using TextString=std::basic_string<char,std::char_traits<char>,TextAllocator<char>>;
using Codepoints=std::basic_string<char32_t,std::char_traits<char32_t>,TextAllocator<char32_t>>;
template<class T> using TextVector=std::vector<T,TextAllocator<T>>;
template<class Key,class Value,class Compare=std::less<Key>>
using TextMap=std::map<Key,Value,Compare,TextAllocator<std::pair<const Key,Value>>>;

inline TextString text_integer(std::int64_t value) {
    text_work_debit(1);char buffer[32];const auto r=std::to_chars(buffer,buffer+sizeof(buffer),value);
    if(r.ec!=std::errc{})throw TextWorkError(TextWorkRefusal::BudgetExceeded);
    return TextString(buffer,r.ptr);
}

}
