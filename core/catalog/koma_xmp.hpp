#pragma once
#include <string>

namespace koma::catalog::xmp {
struct Data {
    int rating=-1,colorTag=-1,favorite=-1;
    std::string recipe,film;
    int version=0;
    bool rejected=false;
};
// Empty fields are distinct from an explicit zero rating.
bool read(const std::string& photo,Data& values) noexcept;
bool write(const std::string& photo,const Data& values,std::string* output=nullptr) noexcept;
} // namespace koma::catalog::xmp
