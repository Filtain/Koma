#pragma once
#include "koma_catalog_store.hpp"
#include "koma_edit.hpp"
#include "koma_geometry.hpp"
#include <functional>
#include <nlohmann/json.hpp>

namespace koma::studio {
using Json=nlohmann::json;

// UTF-8 wire format for hosts that consume the Studio bridge directly.
const Json& field(const Json& object,const char* key);
std::string text(const Json& object,const char* key,const std::string& fallback={});
double number(const Json& object,const char* key,double fallback=0);
Json parse(const std::string& document);
Json defaultEdit(bool original=false);
edit::Film film(const Json& document);
edit::Grade grade(const Json& controls);
geometry::Corrections corrections(const Json& value);
Json lensInfo(const optics::ResolveContext& context,const catalog::Photo& photo,double distance=1000);
catalog::Filter filter(const Json& value);
Json photo(const catalog::Photo& photo,bool available);
Json snapshot(const catalog::Library& library,const std::function<bool(const std::string&)>& available,bool missing);
Json variants(const std::vector<catalog::Variant>& items);
Json histogram(const CFHistogramData& data);
} // namespace koma::studio
