/* feat_ffa_table.cpp : two drawn pictures of Free For All in the style of the game's own windows: the table of a finished match and the line
 * that says who knocked out whom. They are made again only when something in them changes. Nothing of the game's art is stored here; the
 * letters come from the overlay's menu font file (feat_ffa_draw.h). It only draws: whether it is used, never in an online
 * session (jsp_session_on()), is decided by its callers. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include <cmath>
#include <string>
#include <utility>
#include "feat_ffa_table.h"
#include "feat_ffa_draw.h"

using namespace ffa_draw;
namespace {
constexpr Rgb white{1,1,1}, black{}, amber{1,.68f,.04f};
const Shade silver{white,white,{.69f,.68f,.69f},.56f};
Rgb color(uint32_t v) { return {(v&255)/255.f, ((v>>8)&255)/255.f, ((v>>16)&255)/255.f}; }
Rgb grey(float g) { return {g,g,g}; }
Shade player(Rgb c) { return {mix(c,white,.77f),c,mix(c,black,.33f),.51f}; }

// Keep the baseline and cap height fixed for long names.
float span(const char* t, float h, float room, float aspect=1) {
    return std::min(room,font().width(t)*h/font().cap()*aspect);
}
void label(Canvas& cv, float x, float cy, const char* t, float h, float room,
           const Shade& shade, float align=.5f, float aspect=1, float lean=0) {
    float w = span(t,h,room,aspect);
    if (w<=0) return;
    float scale = h/font().cap();
    cv.text(x-align*w,cy-h*.5f,t,scale,shade,1.5f,w/(font().width(t)*scale),lean);
}

// Keys own their strings because the caller can reuse a name buffer.
struct Key {
    std::string data;
    template<class T> void add(T v) { data.append(reinterpret_cast<const char*>(&v),sizeof v); }
    void name(const char* s) { data.append(s); data.push_back(0); }
};
template<int N> struct Cache {
    struct Entry { std::string key; FfaPicture pic; } entries[N];
    int next=0;
    template<class Draw> const FfaPicture* get(Key& k, Draw draw) {
        for (auto& e: entries) if (e.key==k.data) return &e.pic;
        auto& e=entries[next];
        draw(e.pic);
        e.key=std::move(k.data);
        next=(next+1)%N;
        return &e.pic;
    }
};

void panel(Canvas& cv,int H) {
    cv.each(0,0,760,H,[&](float x,float y,Rgb& c,float& a){
        float d=inside(x,y,3,3,757,H-3,6);
        a=.52f*std::clamp(1+d/3,0.f,1.f);
        if (d<0) return;
        a=1;
        if (d<1.4f) { c=grey(.56f+.22f*std::cos(y*.043f)); return; }
        if (y<52) {
            float v=y/52;
            c=grey(.012f+v*v*(x>349+y?.31f:.115f));
        } else if (x<22 || x>738 || y>H-17) {
            float v=std::max(0.f,1-std::abs((y-52)/(H-52)-.39f)*2.2f);
            c=grey(.012f+.36f*v);
        } else if (x>=28 && x<732 && y>=56 && y<H-23) {
            a=.78f;
            c=grey(.024f);
        }
    });
}
constexpr float centers[]={338,432,554,678};
void row(Canvas& cv,const FfaRow& r,float top) {
    Rgb col=color(r.rgba);
    cv.each(28,top,732,top+43,[&](float x,float y,Rgb& c,float& a){
        float v=(y-top)/43, u=x+30*v;
        float g=v<.46f ? .07f+.54f*v : .09f+.13f*v;
        if (u<305) g+=.14f;
        else if (u<397 || (u>=495 && u<641)) g+=.055f;
        if (x<70-24*v) {
            c=player(col).of(v);
            if (x>64-24*v) c=black;
            if (x>67-24*v) c=col;
            a=1;
        } else {
            c=grey(g);
            if (r.winner) c=mix(c,amber,.16f+.34f*g);
            a=.76f;
        }
        if (v<.034f || v>.966f) {
            c=r.winner ? kGold.of(x/732) : grey(v<.5f?.43f:.02f);
            a=r.winner?1:.73f;
        }
    });
    label(cv,76,top+20,r.name,20,198,player(col),0);
    int values[]={r.kos,r.falls,r.damage,r.bursts};
    for(int i=0;i<4;++i)
        label(cv,centers[i],top+21,std::to_string(values[i]).c_str(),23,i==2?125:76,silver,.5f,1.09f,.12f);
}
} // namespace

const FfaPicture* ffa_table(const FfaRow* rows,int n,const char* winner_name,uint32_t winner_rgba) {
    if (!rows || n<2 || n>6 || !font().ok) return nullptr;
    if (!winner_name) winner_name="";
    Key k;
    k.add(n); k.name(winner_name); k.add(winner_rgba);
    for(int i=0;i<n;++i) {
        auto& r=rows[i];
        if (!r.name) return nullptr;
        k.name(r.name); k.add(r.rgba); k.add(r.kos); k.add(r.falls);
        k.add(r.damage); k.add(r.bursts); k.add(r.winner);
    }
    static Cache<4> cache;
    return cache.get(k,[&](FfaPicture& pic){
        int H=116+46*n;
        Canvas cv(760,H);
        panel(cv,H);
        label(cv,26,26,"Results",32,226,silver,0,1,.17f);
        if (*winner_name) {
            std::string title=std::string(winner_name)+" wins!";
            label(cv,731,26,title.c_str(),29,456,player(color(winner_rgba)),1,1.07f,.13f);
        }
        const char* heads[]={"KOs","Falls","Damage","Bursts"};
        label(cv,76,72,"Name",16,198,silver,0);
        for(int i=0;i<4;++i) label(cv,centers[i],72,heads[i],16,i==2?123:88,silver);
        for(int i=0;i<n;++i) row(cv,rows[i],92+46*i);
        finish(cv,760,H,pic);
    });
}


const FfaPicture* ffa_ko_line(const char* by,uint32_t by_rgba,const char* victim,uint32_t victim_rgba,bool out,float size) {
    if (!victim || !font().ok || !(size>0) || !std::isfinite(size)) return nullptr;
    float s=std::min(size,8.f);
    bool scored=by && *by;
    uint32_t accent=scored?by_rgba:victim_rgba;
    Key k;
    k.name(scored?by:""); k.add(accent); k.name(victim); k.add(victim_rgba); k.add(out); k.add(s);
    static Cache<12> cache;
    return cache.get(k,[&](FfaPicture& pic){
        float left=scored?span(by,15,184)+10:0, right=span(victim,15,184);
        float ko=scored?span("K.O.",13,45)+10:0;
        const char* end=out?"OUT": "FELL";
        float tail=out || !scored ? span(end,13,55)+10 : 0;
        int W=(int)std::ceil((52+left+ko+right+tail)*s), H=(int)std::ceil(28*s);
        Canvas cv(W,H);
        cv.each(0,0,W,H,[&](float x,float y,Rgb& c,float& a){
            float t=std::min(x/(55*s),1.f), v=y/H;
            a=t*t*(3-2*t);
            if(v<.92f) {
                c=grey(v<.04f?.46f:.145f*(1-v));
                a*=v<.04f?.55f:.86f;
            } else c=player(color(accent)).of((v-.92f)/.08f);
        });
        float x=W-(10+left+ko+right+tail)*s;
        auto word=[&](const char* t,float h,float w,const Shade& sh){
            label(cv,x,12*s,t,h*s,w*s,sh,0);
        };
        if(scored) {
            word(by,15,184,player(color(by_rgba))); x+=left*s;
            word("K.O.",13,45,kGold); x+=ko*s;
        }
        word(victim,15,184,player(color(victim_rgba))); x+=(right+10)*s;
        if(tail) word(end,13,55,kGold);
        finish(cv,W,H,pic);
    });
}
#endif   // JSP_US_CODE
