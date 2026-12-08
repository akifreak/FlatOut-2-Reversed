// HD texture pack: the game's DXT textures replaced at draw time by the 4x upscaled BC7 ones of
// tools/recomp/upscale (pack_textures.py writes the pack: <name>.dds and index.txt).
//
// - When the game fills level 0 of a DXT texture (the render thread's upload, d3d9_render_thread.inc, or the
//   synchronous UnlockRect), the level's bytes are hashed (xxh64) and looked up in index.txt. The index keys
//   the originals' levels 0, 1 and 2, so a texture loaded with its top levels skipped is found too.
// - A hit links the game's texture to the pack file: a small COM object in the texture's private data, so the
//   link ends when DXVK destroys the texture, whatever path releases it.
// - A loader thread reads the file; the render thread creates the BC7 texture (the BC7U FOURCC of
//   tools/recomp/dxvk-patches, D3DPOOL_MANAGED so Reset keeps it) at the next upload or Present, within a
//   budget per call. Until then the original is drawn.
// - SetTexture binds the replacement in place of the original; GetTexture gives the original back. The game
//   keeps its own texture and memory: nothing in guest memory changes.
// - Textures linked to the same file share one replacement, released when the last of them goes.
//
// The pack is the folder texturepack/ in the game's folder, or FO2_TEXTURE_PACK=<folder>; FO2_TEXTURE_PACK=0
// turns it off. FO2_TEXTURE_PACK_LOG=1 logs each level 0 hashed (hit or miss) and each replacement made.
#include <d3d9.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

// ---- xxh64 (seed 0), as Python's xxhash.xxh64_intdigest ----
constexpr uint64_t P1=11400714785074694791ULL,P2=14029467366897019727ULL,P3=1609587929392839161ULL,
                   P4=9650029242287828579ULL,P5=2870177450012600261ULL;
inline uint64_t rotl(uint64_t x,int r){return (x<<r)|(x>>(64-r));}
inline uint64_t read64(const uint8_t* p){uint64_t v;std::memcpy(&v,p,8);return v;}
inline uint32_t read32(const uint8_t* p){uint32_t v;std::memcpy(&v,p,4);return v;}
inline uint64_t round64(uint64_t acc,uint64_t input){acc+=input*P2;acc=rotl(acc,31);return acc*P1;}
inline uint64_t merge64(uint64_t acc,uint64_t value){acc^=round64(0,value);return acc*P1+P4;}
uint64_t xxh64(const uint8_t* p,size_t length){
    const uint8_t* const end=p+length;uint64_t h;
    if(length>=32){
        uint64_t v1=P1+P2,v2=P2,v3=0,v4=0-P1;
        const uint8_t* const limit=end-32;
        do{v1=round64(v1,read64(p));v2=round64(v2,read64(p+8));v3=round64(v3,read64(p+16));v4=round64(v4,read64(p+24));p+=32;}while(p<=limit);
        h=rotl(v1,1)+rotl(v2,7)+rotl(v3,12)+rotl(v4,18);
        h=merge64(h,v1);h=merge64(h,v2);h=merge64(h,v3);h=merge64(h,v4);
    }else h=P5;
    h+=length;
    for(;p+8<=end;p+=8){h^=round64(0,read64(p));h=rotl(h,27)*P1+P4;}
    if(p+4<=end){h^=uint64_t(read32(p))*P1;h=rotl(h,23)*P2+P3;p+=4;}
    for(;p<end;++p){h^=(*p)*P5;h=rotl(h,11)*P1;}
    h^=h>>33;h*=P2;h^=h>>29;h*=P3;h^=h>>32;
    return h;
}

constexpr D3DFORMAT kBC7=static_cast<D3DFORMAT>(MAKEFOURCC('B','C','7','U'));   // tools/recomp/dxvk-patches/0001
// The private data slot of a game texture that holds its link: {f02b07c7-5e1a-4d2b-9c61-3a1d7e0c4b21}
const GUID kLinkGuid={0xf02b07c7,0x5e1a,0x4d2b,{0x9c,0x61,0x3a,0x1d,0x7e,0x0c,0x4b,0x21}};
const GUID kIUnknown={0x00000000,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

struct Key {uint32_t width,height,file;};
struct File {
    std::string name;
    IDirect3DTexture9* texture=nullptr;   // the replacement, once made (one reference, ours)
    uint32_t users=0;                     // linked game textures
    bool loading=false,failed=false;
};
struct Loaded {uint32_t file;std::vector<uint8_t> bytes;};

std::recursive_mutex mutex;   // the tables below; recursive: a link's destructor can run inside our own calls
std::string packDir;
std::unordered_map<uint64_t,Key> keys;   // index.txt
std::vector<File> files;
std::atomic<bool> enabled{false};      // a pack was found and DXVK takes BC7
std::atomic<bool> anyLinks{false};     // the SetTexture fast path
bool logEach=false;
IDirect3DDevice9* deviceSeen=nullptr;  // the replacements belong to this device
uint64_t replaced=0,replacedBytes=0;

struct Link;
std::unordered_map<IDirect3DBaseTexture9*,Link*> links;   // game texture -> its link

// Lives in the game texture's private data: DXVK releases it when the texture is destroyed.
struct Link final : IUnknown {
    std::atomic<ULONG> references{1};
    IDirect3DBaseTexture9* original;uint32_t file;
    Link(IDirect3DBaseTexture9* original,uint32_t file):original(original),file(file){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid,void** object) override {
        if(!object)return E_POINTER;
        if(std::memcmp(&riid,&kIUnknown,sizeof(GUID))==0){*object=this;AddRef();return S_OK;}
        *object=nullptr;return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++references;}
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left=--references;
        if(!left){forget();delete this;}
        return left;
    }
    void forget(){
        std::lock_guard<std::recursive_mutex> lock(mutex);
        auto found=links.find(original);
        if(found!=links.end()&&found->second==this)links.erase(found);
        File& f=files[file];
        if(f.users&&!--f.users&&f.texture){f.texture->Release();f.texture=nullptr;}
        anyLinks=!links.empty();
    }
};

// ---- the loader thread: reads pack files, at most ~256 MB waiting for the render thread ----
std::mutex loaderMutex;std::condition_variable loaderWake;
std::deque<uint32_t> toLoad;std::deque<Loaded> loaded;size_t loadedBytes=0;
constexpr size_t kLoadedLimit=256u<<20;
void loaderThread(){
    for(;;){
        uint32_t file;std::string path;
        {
            std::unique_lock<std::mutex> lock(loaderMutex);
            loaderWake.wait(lock,[]{return !toLoad.empty()&&loadedBytes<kLoadedLimit;});
            file=toLoad.front();toLoad.pop_front();
        }
        {std::lock_guard<std::recursive_mutex> lock(mutex);path=packDir+"/"+files[file].name;}
        Loaded result{file,{}};
        std::ifstream in(path,std::ios::binary|std::ios::ate);
        if(in){const auto size=in.tellg();result.bytes.resize(size_t(size));in.seekg(0);
            if(!in.read(reinterpret_cast<char*>(result.bytes.data()),size))result.bytes.clear();}
        std::lock_guard<std::mutex> lock(loaderMutex);
        loadedBytes+=result.bytes.size();loaded.push_back(std::move(result));
    }
}
void requestLoad(uint32_t file){
    File& f=files[file];if(f.loading||f.failed||f.texture)return;
    f.loading=true;
    static std::once_flag started;std::call_once(started,[]{std::thread(loaderThread).detach();});
    {std::lock_guard<std::mutex> lock(loaderMutex);toLoad.push_back(file);}
    loaderWake.notify_one();
}

bool loadIndex(){
    const char* env=std::getenv("FO2_TEXTURE_PACK");
    if(env&&std::strcmp(env,"0")==0){std::fprintf(stderr,"Texture pack: off (FO2_TEXTURE_PACK=0)\n");return false;}
    packDir=env&&*env?env:"texturepack";
    logEach=[]{const char* e=std::getenv("FO2_TEXTURE_PACK_LOG");return e&&*e&&*e!='0';}();
    std::ifstream in(packDir+"/index.txt");
    if(!in){if(env)std::fprintf(stderr,"Texture pack: no %s/index.txt\n",packDir.c_str());return false;}
    std::unordered_map<std::string,uint32_t> ids;std::string line;
    while(std::getline(in,line)){
        char hash[17]{},name[256]{};unsigned width=0,height=0;
        if(std::sscanf(line.c_str(),"%16s %ux%u %255s",hash,&width,&height,name)!=4)continue;
        auto id=ids.emplace(name,uint32_t(files.size()));
        if(id.second){files.emplace_back();files.back().name=name;}
        keys[std::strtoull(hash,nullptr,16)]=Key{width,height,id.first->second};
    }
    std::fprintf(stderr,"Texture pack: %s, %zu keys for %zu textures\n",packDir.c_str(),keys.size(),files.size());
    return !keys.empty();
}
bool ready(){
    static const bool found=[]{std::lock_guard<std::recursive_mutex> lock(mutex);const bool ok=loadIndex();enabled=ok;return ok;}();
    return found&&enabled.load(std::memory_order_relaxed);
}

// A BC7 DDS of pack_textures.py (DX10 header, DXGI_FORMAT_BC7_UNORM) -> a managed BC7U texture.
IDirect3DTexture9* makeTexture(IDirect3DDevice9* device,const std::vector<uint8_t>& dds,const std::string& name){
    if(dds.size()<148||std::memcmp(dds.data(),"DDS ",4)||std::memcmp(dds.data()+84,"DX10",4)){
        std::fprintf(stderr,"Texture pack: %s is no DX10 DDS\n",name.c_str());return nullptr;}
    uint32_t height,width,mips,format;
    std::memcpy(&height,dds.data()+12,4);std::memcpy(&width,dds.data()+16,4);std::memcpy(&mips,dds.data()+28,4);std::memcpy(&format,dds.data()+128,4);
    mips=mips?mips:1;
    if(format!=98&&format!=99){std::fprintf(stderr,"Texture pack: %s is not BC7 (DXGI format %u)\n",name.c_str(),format);return nullptr;}
    size_t need=148;
    for(uint32_t level=0,w=width,h=height;level<mips;++level,w=w>1?w/2:1,h=h>1?h/2:1)need+=size_t((w+3)/4)*((h+3)/4)*16;
    if(need>dds.size()){std::fprintf(stderr,"Texture pack: %s is cut short\n",name.c_str());return nullptr;}
    IDirect3DTexture9* texture=nullptr;
    const HRESULT status=device->CreateTexture(width,height,mips,0,kBC7,D3DPOOL_MANAGED,&texture,nullptr);
    if(FAILED(status)){
        std::fprintf(stderr,"Texture pack: DXVK made no BC7 texture (%08x): built without tools/recomp/dxvk-patches? Pack off\n",unsigned(status));
        enabled=false;return nullptr;
    }
    const uint8_t* src=dds.data()+148;
    for(uint32_t level=0,w=width,h=height;level<mips;++level,w=w>1?w/2:1,h=h>1?h/2:1){
        const uint32_t rowBytes=((w+3)/4)*16,rows=(h+3)/4;D3DLOCKED_RECT locked{};
        if(FAILED(texture->LockRect(level,&locked,nullptr,0))||!locked.pBits){texture->Release();return nullptr;}
        for(uint32_t row=0;row<rows;++row)std::memcpy(static_cast<uint8_t*>(locked.pBits)+size_t(row)*locked.Pitch,src+size_t(row)*rowBytes,rowBytes);
        texture->UnlockRect(level);src+=size_t(rowBytes)*rows;
    }
    replacedBytes+=need-148;
    return texture;
}

// Files the loader has read become textures, up to `budget` bytes a call (the rest waits for the next).
void drain(IDirect3DDevice9* device,size_t budget){
    for(size_t done=0;done<budget;){
        Loaded item;
        {
            std::lock_guard<std::mutex> lock(loaderMutex);
            if(loaded.empty())break;
            item=std::move(loaded.front());loaded.pop_front();loadedBytes-=item.bytes.size();
        }
        loaderWake.notify_one();
        done+=item.bytes.size();
        std::lock_guard<std::recursive_mutex> lock(mutex);
        File& f=files[item.file];f.loading=false;
        if(!f.users||f.texture||!enabled)continue;   // its game textures went meanwhile
        if(item.bytes.empty()){f.failed=true;std::fprintf(stderr,"Texture pack: cannot read %s/%s\n",packDir.c_str(),f.name.c_str());continue;}
        f.texture=makeTexture(device,item.bytes,f.name);
        if(!f.texture){f.failed=true;continue;}
        if(!replaced++)std::fprintf(stderr,"Texture pack: first replacement made (%s)\n",f.name.c_str());
        if(logEach)std::fprintf(stderr,"Texture pack: %s made (%llu so far, %.0f MB)\n",f.name.c_str(),(unsigned long long)replaced,replacedBytes/1048576.0);
    }
}

// A new device (the game made another): the replacements of the old one cannot be bound to it.
void noteDevice(IDirect3DDevice9* device){
    if(device==deviceSeen)return;
    const bool again=deviceSeen!=nullptr;deviceSeen=device;
    if(again)for(uint32_t file=0;file<files.size();++file){
        File& f=files[file];if(f.texture){f.texture->Release();f.texture=nullptr;}
        if(f.users)requestLoad(file);
    }
}

// GetTexture's answer per sampler: the original bound last and the replacement bound for it
struct StageBinding {IDirect3DBaseTexture9* original=nullptr;IDirect3DBaseTexture9* replacement=nullptr;};
StageBinding stages[20];
StageBinding* stageSlot(DWORD stage){
    if(stage<16)return &stages[stage];
    if(stage>=D3DVERTEXTEXTURESAMPLER0&&stage<=D3DVERTEXTEXTURESAMPLER3)return &stages[16+stage-D3DVERTEXTEXTURESAMPLER0];
    return nullptr;
}

}  // namespace

// Level `level` of `texture` was filled with these bytes (rows of `rowBytes`, `pitch` apart). Render thread.
void fo2TexturePackUpload(IDirect3DTexture9* texture,uint32_t level,const void* bytes,uint32_t pitch,uint32_t rows,uint32_t rowBytes){
    if(level||!texture||!bytes||!ready())return;
    D3DSURFACE_DESC desc{};
    if(FAILED(texture->GetLevelDesc(0,&desc))||desc.Format<D3DFMT_DXT1||desc.Format>D3DFMT_DXT5)return;
    if(desc.Usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL))return;
    const uint32_t block=desc.Format==D3DFMT_DXT1?8:16;
    if(rowBytes!=((desc.Width+3)/4)*block||rows!=(desc.Height+3)/4||pitch<rowBytes)return;   // a part of the level
    IDirect3DDevice9* device=nullptr;
    if(FAILED(texture->GetDevice(&device))||!device)return;
    std::lock_guard<std::recursive_mutex> lock(mutex);
    noteDevice(device);
    texture->FreePrivateData(kLinkGuid);   // new contents: an earlier link ends (its destructor unlinks)
    uint64_t hash;
    if(pitch==rowBytes)hash=xxh64(static_cast<const uint8_t*>(bytes),size_t(rowBytes)*rows);
    else{
        std::vector<uint8_t> packed(size_t(rowBytes)*rows);
        for(uint32_t row=0;row<rows;++row)std::memcpy(packed.data()+size_t(row)*rowBytes,static_cast<const uint8_t*>(bytes)+size_t(row)*pitch,rowBytes);
        hash=xxh64(packed.data(),packed.size());
    }
    auto key=keys.find(hash);
    const bool hit=key!=keys.end()&&key->second.width==desc.Width&&key->second.height==desc.Height;
    if(logEach)std::fprintf(stderr,"Texture pack: %016llx %ux%u DXT%c %s\n",(unsigned long long)hash,desc.Width,desc.Height,
        char('0'+(desc.Format-D3DFMT_DXT1)/(D3DFMT_DXT2-D3DFMT_DXT1)+1),hit?files[key->second.file].name.c_str():"-");
    if(hit){
        const uint32_t file=key->second.file;
        Link* link=new Link(texture,file);
        if(SUCCEEDED(texture->SetPrivateData(kLinkGuid,static_cast<IUnknown*>(link),sizeof(IUnknown*),D3DSPD_IUNKNOWN))){
            links[texture]=link;++files[file].users;anyLinks=true;requestLoad(file);
        }
        link->Release();   // the private data holds it now (or nothing, and it is gone)
    }
    drain(device,64u<<20);   // a level loading: what the loader has ready
    device->Release();
}

// After Present: the replacements read meanwhile (up to 96 MB a frame). Render thread.
void fo2TexturePackFrame(IDirect3DDevice9* device){
    if(!enabled.load(std::memory_order_relaxed)||!anyLinks.load(std::memory_order_relaxed))return;
    std::lock_guard<std::recursive_mutex> lock(mutex);
    noteDevice(device);
    drain(device,96u<<20);
}

// SetTexture: what to bind in place of the game's texture.
extern "C" int fo2SettingGet(uint32_t setting);   // guest_settings.inc: Settings.Visual.HDTextures is 3, -1 before the game's settings
IDirect3DBaseTexture9* fo2TexturePackBind(DWORD stage,IDirect3DBaseTexture9* texture){
    StageBinding* slot=stageSlot(stage);
    // "HD textures" off in the game's graphics options: the originals are bound, the replacements stay loaded
    if(!anyLinks.load(std::memory_order_relaxed)||!texture||fo2SettingGet(3)==0){if(slot)*slot={};return texture;}
    std::lock_guard<std::recursive_mutex> lock(mutex);
    IDirect3DBaseTexture9* bound=texture;
    auto found=links.find(texture);
    if(found!=links.end()&&enabled.load(std::memory_order_relaxed))
        if(IDirect3DTexture9* replacement=files[found->second->file].texture)bound=replacement;
    if(slot)*slot={texture,bound==texture?nullptr:bound};
    return bound;
}

// GetTexture: the device's answer (one reference) -> the game's own texture.
IDirect3DBaseTexture9* fo2TexturePackOriginal(DWORD stage,IDirect3DBaseTexture9* texture){
    StageBinding* slot=stageSlot(stage);
    if(!texture||!slot||!slot->replacement||texture!=slot->replacement)return texture;
    slot->original->AddRef();texture->Release();
    return slot->original;
}
