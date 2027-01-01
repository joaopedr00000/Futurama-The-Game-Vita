// VFS over the user's disc; see Vfs.h.
#include "core/fs/Vfs.h"
#include "platform/vita/Diagnostics.h"

#include <cstdio>
#include <algorithm>
#include <filesystem>
#include <fstream>
#ifdef FUT_VITA
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>
#endif

namespace fut::fs {
namespace {

// A disc path inside a folder source, matched case-insensitively component by component.
bool ResolveInFolder(const std::string& root, const std::string& name, std::filesystem::path& out) {
    namespace sfs = std::filesystem;
    sfs::path cur(root);
    const std::string norm = Xdvdfs::Normalize(name);
    size_t pos = 0;
    while (pos <= norm.size()) {
        const size_t next = norm.find('/', pos);
        const std::string part = norm.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        pos = next == std::string::npos ? norm.size() + 1 : next + 1;
        if (part.empty()) continue;
        if (part == "." || part == "..") return false;
        bool found = false;
#ifdef FUT_VITA
        const auto exact=cur/part;
        SceIoStat st{};
        if(sceIoGetstat(exact.string().c_str(),&st)>=0) {cur=exact;continue;}
        const int fd=sceIoDopen(cur.string().c_str());
        if(fd<0)return false;
        SceIoDirent de{};
        while(sceIoDread(fd,&de)>0){
            if(Xdvdfs::Normalize(de.d_name)==part){cur/=de.d_name;found=true;break;}
        }
        sceIoDclose(fd);
#else
        std::error_code ec;
        if (sfs::exists(cur / part, ec)) {cur /= part;continue;}
        for (const auto& entry : sfs::directory_iterator(cur, ec)) {
            if (Xdvdfs::Normalize(entry.path().filename().string()) == part) {
                cur = entry.path();
                found = true;
                break;
            }
        }
        #endif
        if (!found) return false;
    }
    out = cur;
    return true;
}

}  // namespace

#ifdef FUT_VITA
Vfs::~Vfs(){CloseDescriptors();}
void Vfs::CloseDescriptors() const {for(const auto& [path,fd]:descriptors_)sceIoClose(fd);descriptors_.clear();}
#endif
bool Vfs::Open(const std::string& source, std::string& error) {
    namespace sfs = std::filesystem;
    image_.reset();
    directory_.clear();
#ifdef FUT_VITA
    CloseDescriptors();resolved_.clear();
    for(auto& entry:assets_)entry={};
    deathImage_={};
#endif
    archives_ = ArchiveSet();
    std::error_code ec;
#ifdef FUT_VITA
    SceIoStat st{};
    const bool isDir=sceIoGetstat(source.c_str(),&st)>=0&&SCE_S_ISDIR(st.st_mode);
#else
    const bool isDir=sfs::is_directory(source,ec);
#endif
    if (isDir) {
        directory_ = source;
    } else {
        image_ = std::make_unique<Xdvdfs>();
        if (!image_->Open(source, error)) {
            image_.reset();
            return false;
        }
    }
    // Keep regional data consistent and audit every archive, even after a gap.
#ifdef FUT_VITA
    pal_ = Mount("sysPAL.img");
    if (!pal_ && !Mount("sysNTSC.img")) {
        error="missing system archive sysPAL.img/sysNTSC.img"; return false;
    }
    unsigned found=0;
    char name[32];
    for(unsigned n=0;n<100;++n) {
        std::snprintf(name,sizeof name,pal_?"FutPAL%02u.img":"FutNTSC%02u.img",n);
        u64 length=0;
        if(!DiscFileSize(name,length)) continue;
        if(!Mount(name)) {
            std::fprintf(stderr,"[bandwidth-bound][archive table invalid] %s\n",name);
            continue;
        }
        if(n!=found) std::fprintf(stderr,"[bandwidth-bound][archive numbering gap] mounted %s\n",name);
        ++found;
        std::fprintf(stderr,"[boot][archive] %s bytes=%llu\n",name,(unsigned long long)length);
    }
    if(!found) { error="no regional Fut*.img level archives"; return false; }
    std::fprintf(stderr,"[boot][archive audit] region=%s level_archives=%u\n",pal_?"PAL":"NTSC",found);
#else
    // orig: 0x000D2730.
    pal_ = Mount("sysPAL.img");
    if (!pal_) Mount("sysNTSC.img");
    u32 n = 0;
    char name[32];
    for (; n < 100; ++n) {
        std::snprintf(name, sizeof name, "FutPAL%02u.img", n);
        if (!Mount(name)) break;
    }
    if (n == 0) {
        for (; n < 100; ++n) {
            std::snprintf(name, sizeof name, "FutNTSC%02u.img", n);
            if (!Mount(name)) break;
        }
    } else {
        pal_ = true;
    }
#endif
    if (archives_.Count() == 0) {
        error = "no game archives (sys*.img / Fut*.img) on the disc";
        return false;
    }
    return true;
}

bool Vfs::DiscFileSize(const std::string& path, u64& size) const {
    if (image_) {
        const Xdvdfs::Entry* e = image_->Find(path);
        if (!e || e->directory) return false;
        size = e->size;
        return true;
    }
    std::filesystem::path p;
#ifdef FUT_VITA
    SceIoStat st{};
    if(!ResolveInFolder(directory_,path,p)||sceIoGetstat(p.string().c_str(),&st)<0||!SCE_S_ISREG(st.st_mode))return false;
    size=static_cast<u64>(st.st_size);return true;
#else
    std::error_code ec;
    if (!ResolveInFolder(directory_, path, p) || !std::filesystem::is_regular_file(p, ec)) return false;
    size = std::filesystem::file_size(p, ec);
    return !ec;
#endif
}

bool Vfs::ReadDisc(const std::string& path, u64 offset, void* out, size_t size) const {
    VD_SCOPE(Disc);
#ifdef FUT_VITA
    const size_t requested=size;
#endif
    if (image_) {
        const Xdvdfs::Entry* e = image_->Find(path);
        if (!e || e->directory || offset > e->size || size > e->size - offset) {
#ifdef FUT_VITA
            vita_diag::Error("iso",path.c_str(),"missing_or_range");
#endif
            return false;
        }
        const bool ok=size==0 || image_->Read(e->offset+offset,out,size);
#ifdef FUT_VITA
        if(ok)vita_diag::ioBytes+=size;else vita_diag::Error("iso",path.c_str(),"read_failed");
        if(vita_diag::verbose)std::fprintf(stderr,"[diag][iso] path=%s offset=%llu bytes=%u ok=%d\n",path.c_str(),(unsigned long long)offset,unsigned(size),int(ok));
#endif
        return ok;
    }
    std::filesystem::path p;
#ifdef FUT_VITA
    const auto cached=resolved_.find(path);
    if(cached!=resolved_.end()) p=cached->second;
    else {
        if(!ResolveInFolder(directory_,path,p)){vita_diag::Error("disc",path.c_str(),"path_not_found");return false;}
        if(resolved_.size()<1024)resolved_.emplace(path,p.string());
    }
    int fd=-1;bool retained=false;
    const auto existing=descriptors_.find(path);
    if(existing!=descriptors_.end()){fd=existing->second;retained=true;}
    else {
        fd=sceIoOpen(p.string().c_str(),SCE_O_RDONLY,0);
        if(fd<0){resolved_.erase(path);vita_diag::Error("disc",path.c_str(),"open",fd);return false;}
        if(descriptors_.size()<12){descriptors_.emplace(path,fd);retained=true;}
    }
    bool ok=true;auto* dst=static_cast<u8*>(out);
    while(size){
        const int got=sceIoPread(fd,dst,std::min<size_t>(size,1u<<20),static_cast<SceOff>(offset+requested-size));
        if(got<=0){ok=false;vita_diag::Error("disc",path.c_str(),"pread_or_short_read",got);break;}
        dst+=got;size-=size_t(got);
    }
    if(!retained || !ok){sceIoClose(fd);if(retained)descriptors_.erase(path);}
    vita_diag::ioBytes+=requested-size;
    if(!ok)vita_diag::Error("disc",path.c_str(),"incomplete_read");
    if(vita_diag::verbose)std::fprintf(stderr,"[diag][disc] %s offset=%llu bytes=%u done=%u ok=%d\n",path.c_str(),(unsigned long long)offset,unsigned(requested),unsigned(requested-size),int(ok));
    return ok;
#else
    if (!ResolveInFolder(directory_, path, p)) return false;
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    in.seekg(static_cast<std::streamoff>(offset));
    in.read(static_cast<char*>(out), static_cast<std::streamsize>(size));
    return static_cast<size_t>(in.gcount()) == size;
#endif
}

bool Vfs::Mount(const std::string& imgName) {          // orig: MountArchive 0x00140040 (table read like ReadTable)
    u64 fileSize;
    if (!DiscFileSize(imgName, fileSize) || fileSize < 4) return false;
    u32 tableSize;
    if (!ReadDisc(imgName, 0, &tableSize, 4) || tableSize < 4 || tableSize > fileSize || tableSize > (64u << 20)) return false;
    std::vector<u8> table(tableSize);
    if (!ReadDisc(imgName, 0, table.data(), tableSize)) return false;
    archives_.Add(imgName, ImgArchive(std::move(table)));
    return true;
}

bool Vfs::ReadFile(const std::string& name, std::vector<u8>& out) const {
    VD_SCOPE(File);
#ifdef FUT_VITA
    ++vita_diag::files;
    const bool death=name.ends_with("\\Death.nif")||name.ends_with("/Death.nif");
    auto& asset=death?deathImage_:assets_[std::hash<std::string>{}(name)&127];
    if(!asset.bytes.empty()&&asset.name==name){out=asset.bytes;return true;}
    auto remember=[&](){
        if(!out.empty()&&out.size()<=(death?1152*1024:16384)){
            asset.name=name;
            asset.bytes=std::vector<u8>(out);
        }
        return true;
    };
    const auto started=vita_diag::Now();
    auto done=[&](bool ok){if(!ok){++vita_diag::misses;vita_diag::Error("file",name.c_str(),"lookup_or_read_failed");} if(vita_diag::verbose || vita_diag::Now()-started>10000)std::fprintf(stderr,"[diag][file] name=%s ok=%d bytes=%u us=%llu\n",name.c_str(),int(ok),unsigned(out.size()),(unsigned long long)(vita_diag::Now()-started));return ok;};
#else
    auto done=[](bool ok){return ok;};
#endif
    ArchiveSet::Hit hit;
    if (archives_.Find(name.c_str(), hit)) {
        out.resize(hit.size);
        const bool ok=done(hit.size == 0 || ReadDisc(archives_.PathOf(hit.archive), hit.offset, out.data(), hit.size));
#ifdef FUT_VITA
        if(ok)return remember();
#endif
        return ok;
    }
    u64 size;
    if (!DiscFileSize(name, size)) return done(false);
    out.resize(static_cast<size_t>(size));
    const bool ok=done(size == 0 || ReadDisc(name, 0, out.data(), static_cast<size_t>(size)));
#ifdef FUT_VITA
    if(ok)return remember();
#endif
    return ok;
}

bool Vfs::Exists(const std::string& name) const {
    ArchiveSet::Hit hit;
    u64 size;
    return archives_.Find(name.c_str(), hit) || DiscFileSize(name, size);
}

}  // namespace fut::fs
