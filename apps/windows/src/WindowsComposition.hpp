#pragma once
#include "WindowsIO.hpp"
#include "koma_document.hpp"
#include "koma_canvas.hpp"
#include <functional>

namespace koma::windows {
template<class T> using Print=studio::Canvas<T>;
using Info=studio::Json;

Info metadata(const catalog::Photo& photo);
template<class T>
studio::Inset decorate(Print<T>& image,const catalog::Photo& photo,const Info& doc,bool onlyDate=false);
template<class T>
Print<T> join(const Print<T>& left,const Print<T>& right,const Info& options,const std::string& code);
template<class T>
Print<T> contactSheet(const std::vector<catalog::Photo>& photos,const Info& options,
                      const std::function<Print<T>(size_t)>& imageAt);
} // namespace koma::windows
