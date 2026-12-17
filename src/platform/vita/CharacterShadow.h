#pragma once
namespace fut::vita_shadow {
inline bool silhouette=false;
struct Scope { bool old=silhouette; Scope(){silhouette=true;} ~Scope(){silhouette=old;} };
}
