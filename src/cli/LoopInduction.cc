#include "LoopInduction.h"
#include "LoopCorrespondence.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <map>
#include <set>
#include <string>

namespace infocell::cli::induction {
namespace {
using script::Grid;
using script::Pairs;
using Row = std::vector<int>;
using Matrix = std::vector<Row>;

struct Bits {
    std::vector<uint64_t> w;
    explicit Bits(size_t n) : w((n+63)/64) {}
    void add(size_t i) { w[i/64] |= uint64_t(1) << (i%64); }
    bool has(size_t i) const { return (w[i/64] >> (i%64)) & 1; }
    int count() const {
        int n=0;
        for(auto x:w) n+=std::popcount(x);
        return n;
    }
    int common(const Bits& b) const {
        int n=0;
        for(size_t i=0;i<w.size();++i) n+=std::popcount(w[i]&b.w[i]);
        return n;
    }
    void keep(const Bits& b) {
        for(size_t i=0;i<w.size();++i) w[i]&=b.w[i];
    }
    void remove(const Bits& b) {
        for(size_t i=0;i<w.size();++i) w[i]&=~b.w[i];
    }
};

struct Samples {
    Matrix values;
    Row desired, demo;
    std::vector<std::string> names;
    int actions=0;
    void append(const Grid& g, const Grid& out, int pair) {
        int h=int(g.size()),w=int(g[0].size());
        std::array<int,10> freq{};
        for(auto& row:g)for(int c:row) ++freq[c];
        int bg=int(std::max_element(freq.begin(),freq.end())-freq.begin());
        auto cell=[&](int x,int y){return x<0||y<0||x>=w||y>=h?-1:g[y][x];};
        constexpr int dx[]={1,0,-1,0,1,-1,-1,1}, dy[]={0,1,0,-1,1,1,-1,-1};
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
            int c=g[y][x];
            bool first=values.empty();
            Row r;
            r.reserve(220);
            auto add=[&](int v,const char* name,int i=-1){
                r.push_back(v);
                if(first)names.push_back(std::string(name)+(i<0?"":std::to_string(i)));
            };
            add(c,"self");
            add(bg,"background");
            int near=-1,best=100, n4=0,n8=0,other=0;
            int adjacent[8],ray[8],dist[8];
            for(int d=0;d<8;++d){
                int a=cell(x+dx[d],y+dy[d]);
                adjacent[d]=a;
                if(a>=0&&a!=bg){ ++n8; n4+=d<4; other+=a!=c; }
                add(a,"adjacent",d);
            }
            for(int d=0;d<8;++d){
                int k=1,v=adjacent[d];
                while(v>=0 && v==bg){++k; v=cell(x+k*dx[d],y+k*dy[d]);}
                ray[d]=v;
                dist[d]=k;
                add(v,"visible",d);
                if(v>=0&&k<best){best=k;near=v;}
            }
            add(near,"nearest");
            for(int d=0;d<8;++d){
                int k=1,v=adjacent[d];
                while(v==c){++k;v=cell(x+k*dx[d],y+k*dy[d]);}
                add(v,"different",d);
            }
            for(int k=2;k<=4;++k)for(int d=0;d<8;++d)
                add(cell(x+k*dx[d],y+k*dy[d]),"offset",8*k+d);
            for(int d=0;d<8;++d)
                add(cell(x+2*dx[d]+dy[d],y+2*dy[d]-dx[d]),"skew",d);
            add(g[y][w-1-x],"mirrorX");
            add(g[h-1-y][x],"mirrorY");
            add(g[h-1-y][w-1-x],"rotate");
            add(cell(y,x),"transpose");
            add(g[0][x],"top");
            add(g[h-1][x],"bottom");
            add(g[y][0],"left");
            add(g[y][w-1],"right");
            for(int k=0;k<10;++k)add(k,"literal",k);
            actions=int(r.size());
            add(c==bg,"empty");
            add(n4,"count4");
            add(n8,"count8");
            add(other,"others");
            add(x==0||x==w-1,"side");
            add(y==0||y==h-1,"edge");
            add(std::min({x,y,h-1-y,w-1-x}),"layer");
            add(x%2,"xParity");
            add(y%2,"yParity");
            add((x+y)%2,"parity");
            for(int d=0;d<8;++d){
                int opp=d/4*4+(d+2)%4;
                add(adjacent[d]==c,"same",d);
                add(adjacent[d]>=0&&adjacent[d]!=bg,"occupied",d);
                add(ray[d]>=0,"sees",d);
                add(ray[d]==c,"seesSelf",d);
                add(ray[d]>=0&&ray[d]==ray[opp],"between",d);
                add(dist[d]<dist[opp],"nearer",d);
                add(std::min(5,dist[d]),"distance",d);
            }
            values.push_back(std::move(r));
            desired.push_back(out.empty()?-1:out[y][x]);
            demo.push_back(pair);
        }
    }
};

struct Test { int feature,value; bool equal; };
struct Clause {
    int action;
    std::vector<Test> tests;
    int predict(const Row& r) const {
        for(auto t:tests)if((r[t.feature]==t.value)!=t.equal)return -1;
        return r[action];
    }
};
using Program=std::vector<Clause>;

struct Condition {
    Test test;
    Bits mask;
};

std::vector<Condition> conditions(const Samples& s){
    size_t n=s.values.size();
    std::vector<Condition> result;
    std::set<std::vector<uint64_t>> seen;
    Bits full(n);
    for(size_t i=0;i<n;++i)full.add(i);
    for(int f=0;f<int(s.names.size());++f){
        std::map<int,Bits> classes;
        for(size_t i=0;i<n;++i)classes.try_emplace(s.values[i][f],n).first->second.add(i);
        if(classes.size()<2)continue;
        for(auto& [v,m]:classes){
            if(seen.insert(m.w).second)result.push_back({{f,v,true},m});
            if(classes.size()>2){
                Bits inv=full;
                inv.remove(m);
                if(seen.insert(inv.w).second)result.push_back({{f,v,false},std::move(inv)});
            }
        }
    }
    return result;
}

struct Action {
    int feature;
    Bits good,bad;
};

std::optional<Program> fit(const Samples& s, int mode,bool single){
    size_t n=s.values.size();
    auto tests=conditions(s);
    Bits need(n);
    for(size_t i=0;i<n;++i)if(s.values[i][0]!=s.desired[i])need.add(i);
    std::vector<Action> acts;
    std::set<std::pair<std::vector<uint64_t>,std::vector<uint64_t>>> seen;
    for(int a=1;a<s.actions;++a){
        Action act{a,Bits(n),Bits(n)};
        for(size_t i=0;i<n;++i){
            int v=s.values[i][a];
            if(v<0||v==s.values[i][0])continue;
            (v==s.desired[i]?act.good:act.bad).add(i);
        }
        if(act.good.count()&&seen.emplace(act.good.w,act.bad.w).second)acts.push_back(std::move(act));
    }
    Program p;
    int complexity=0;
    while(need.count() && p.size()<10){
        double best=0;
        Clause winner{};
        Bits covered(n);
        for(auto& act:acts){
            Bits good=act.good,bad=act.bad;
            good.keep(need);
            int hits=good.count(),errors=bad.count();
            if(hits==0||hits<best)continue;
            Clause clause{act.feature,{}};
            while(errors&&clause.tests.size()<5){
                double score=-1;
                const Condition* top=nullptr;
                for(auto& cond:tests){
                    int h=good.common(cond.mask);
                    if(!h)continue;
                    int e=bad.common(cond.mask);
                    if(e>=errors)continue;
                    double value= mode==0 ? double(h)*h/(h+4*e) : double(h)*(errors-e)/(errors+e*3.0);
                    if(value>score){top=&cond;score=value;}
                }
                if(!top)break;
                good.keep(top->mask);
                bad.keep(top->mask);
                hits=good.count();errors=bad.count();
                clause.tests.push_back(top->test);
            }
            if(errors||hits<2)continue;
            int first=-1;
            bool shared=false;
            for(size_t i=0;i<n;++i)if(good.has(i)){
                if(first<0)first=s.demo[i];
                else if(first!=s.demo[i]){shared=true;break;}
            }
            if(!shared&&s.demo.back()>0)continue;
            double score=hits/(1.0+clause.tests.size()+0.3*(act.feature>=s.actions-10));
            if(score>best){best=score;covered=good;winner=clause;}
        }
        if(!best)return {};
        if(single)return Program{winner};
        need.remove(covered);
        complexity+=1+int(winner.tests.size());
        if(complexity>32)return {};
        p.push_back(std::move(winner));
    }
    if(need.count()||p.empty())return {};
    return p;
}

std::optional<Grid> applyRules(const Program& p,const Grid& g){
    Samples s;
    s.append(g,{},0);
    Grid out=g;
    size_t i=0;
    for(auto& row:out)for(int& c:row){
        auto& r=s.values[i++];
        for(auto& clause:p){
            int v=clause.predict(r);
            if(v<0||v==r[0])continue;
            if(c!=r[0]&&c!=v)return {};
            c=v;
        }
    }
    return out;
}

Grid turn(const Grid& g){
    Grid t(g[0].size(),Row(g.size()));
    for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x)t[x][g.size()-1-y]=g[y][x];
    return t;
}

Samples observe(const Pairs& pairs, bool rotate){
    Samples s;
    for(size_t i=0;i<pairs.size();++i){
        auto [g,out]=pairs[i];
        for(int k=0;k<(rotate?4:1);++k){
            s.append(g,out,int(i));
            if(rotate){g=turn(g);if(!out.empty())out=turn(out);}
        }
    }
    return s;
}

std::optional<Grid> tick(const Program& p,const Grid& g,bool rotate){
    if(!rotate)return applyRules(p,g);
    Grid out=g,in=g;
    for(int k=0;k<4;++k){
        auto delta=applyRules(p,in);
        if(!delta)return {};
        for(size_t y=0;y<in.size();++y)for(size_t x=0;x<in[y].size();++x){
            int v=(*delta)[y][x];
            if(v==in[y][x])continue;
            if(out[y][x]!=in[y][x]&&out[y][x]!=v)return {};
            out[y][x]=v;
        }
        in=turn(in);out=turn(out);
    }
    return out;
}

std::optional<Grid> iterate(const Program& p,const Grid& g,bool rotate,bool repeat){
    auto state=tick(p,g,rotate);
    if(!repeat)return state;
    for(size_t k=0;state&&k<g.size()+g[0].size();++k){
        auto next=tick(p,*state,rotate);
        if(next==state)return state;
        state=std::move(next);
    }
    return {};
}

bool replay(const Program& p,const Pairs& pairs,bool rotate,bool repeat){
    for(auto& [g,out]:pairs)if(iterate(p,g,rotate,repeat)!=out)return false;
    return true;
}

std::optional<Program> grow(Pairs states,bool rotate){
    Program p;
    for(int step=0;step<6;++step){
        auto s=observe(states,rotate);
        auto clause=fit(s,0,true);
        if(!clause)return {};
        p.push_back(clause->front());
        for(int t=0;t<64;++t){
            bool progress=false,solved=true;
            for(auto& [g,out]:states){
                auto next=tick(p,g,rotate);
                if(!next)return {};
                if(*next!=g){
                    for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x)
                        if((*next)[y][x]!=g[y][x]&&(*next)[y][x]!=out[y][x])return {};
                    progress=true;
                    g=std::move(*next);
                }
                solved&=g==out;
            }
            if(solved)return p;
            if(!progress)break;
        }
    }
    return {};
}

std::string describe(const Program& p,const Samples& s){
    std::string text="induce";
    for(auto& c:p){
        text+=" [";
        for(auto t:c.tests)text+=s.names[t.feature]+(t.equal?"=":"!=")+std::to_string(t.value)+" ";
        text+="->"+s.names[c.action]+"]";
    }
    return text;
}
struct Region {
    int l,r,t,b,color;
    std::vector<std::pair<int,int>> points;
};

std::vector<Region> regions(const Grid& g,int bg,int mode) {
    std::vector<Region> result;
    Grid rest=g;
    int h=int(g.size()),w=int(g[0].size());
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        if(rest[y][x]==bg)continue;
        int c=g[y][x];
        Region a{x,x,y,y,c,{{x,y}}};
        rest[y][x]=bg;
        if(mode==3){
            for(int j=0;j<h;++j)for(int i=0;i<w;++i)if(rest[j][i]==c){
                a.points.emplace_back(i,j);rest[j][i]=bg;
            }
        }
        for(size_t k=0;k<a.points.size();++k){
            auto [i,j]=a.points[k];
            a.l=std::min(a.l,i);a.r=std::max(a.r,i);
            a.t=std::min(a.t,j);a.b=std::max(a.b,j);
            if(mode==3)continue;
            for(int v=std::max(0,j-1);v<h&&v<=j+1;++v)
                for(int u=std::max(0,i-1);u<w&&u<=i+1;++u){
                    if((mode==0||mode==4)&&u!=i&&v!=j)continue;
                    if(rest[v][u]==bg||(mode!=2&&mode!=4&&rest[v][u]!=c))continue;
                    rest[v][u]=bg;a.points.emplace_back(u,v);
                }
        }
        result.push_back(std::move(a));
    }
    return result;
}

int background(const Grid& g){
    std::array<int,10> freq{};
    for(auto& row:g)for(int c:row)++freq[c];
    return int(std::max_element(freq.begin(),freq.end())-freq.begin());
}

struct Frame {
    int mode, axis;
    bool fold;
};

struct Projection {
    Samples s;
    bool append(const Grid& g,const Grid& out,int demo,Frame frame){
        int bg=background(g);
        auto objects=regions(g,bg,frame.mode);
        if(objects.empty())return false;
        int h=int(g.size()),w=int(g[0].size());
        int largest=0,smallest=h*w;
        for(auto& a:objects){
            largest=std::max(largest,int(a.points.size()));
            smallest=std::min(smallest,int(a.points.size()));
        }
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
            int best=10000;
            std::vector<int> owners;
            for(int i=0;i<int(objects.size());++i){
                auto& a=objects[i];
                int u=std::max({a.l-x,x-a.r,0}),v=std::max({a.t-y,y-a.b,0});
                int d=u*u+v*v;
                if(d>best)continue;
                if(d<best){best=d;owners.clear();}
                owners.push_back(i);
            }
            auto& a=objects[owners[0]];
            int l=a.l,r=a.r,t=a.t,b=a.b;
            int u=x,v=y,ww=w,hh=h;
            bool flipX=frame.fold&&l+r>w-1,flipY=frame.fold&&t+b>h-1;
            if(flipX){u=w-1-u;l=w-1-a.r;r=w-1-a.l;}
            if(flipY){v=h-1-v;t=h-1-a.b;b=h-1-a.t;}
            bool swap=frame.axis==1?r-l<b-t:frame.axis==2&&std::min(l,w-1-r)>std::min(t,h-1-b);
            if(swap){std::swap(l,t);std::swap(r,b);std::swap(u,v);std::swap(ww,hh);}
            int du=2*u-l-r,dv=2*v-t-b;
            int dx=std::abs(du),dy=std::abs(dv);
            int sx=r-l,sy=b-t;
            int ex=dx-sx,ey=dy-sy;
            auto cell=[&](int i,int j){
                if(swap)std::swap(i,j);
                if(flipX)i=w-1-i;if(flipY)j=h-1-j;
                return i<0||i>=w||j<0||j>=h?-1:g[j][i];
            };
            bool first=s.values.empty();
            Row z;
            auto add=[&](int n,const char* name){z.push_back(n);if(first)s.names.push_back(name);};
            add(g[y][x],"self");
            add(a.color,"owner");
            add(bg,"bg");
            add(cell(l+r-u,v),"reflectX");
            add(cell(u,t+b-v),"reflectY");
            add(cell(l+r-u,t+b-v),"opposite");
            add(cell(u,(t+b)/2),"onRow");
            add(cell((l+r)/2,v),"onCol");
            add(cell(l,t),"corner");
            add(cell((l+r)/2,(t+b)/2),"middle");
            add(cell(l,v),"left");add(cell(r,v),"right");
            add(cell(u,t),"top");add(cell(u,b),"bottom");
            add(cell(l+(u-l+ww*(sx+1))%(sx+1),t+(v-t+hh*(sy+1))%(sy+1)),"tile");
            int second=-1, next=10000, nextOther=-1, otherBest=10000;
            for(int i=0;i<int(objects.size());++i){
                if(i==owners[0])continue;
                auto& q=objects[i];
                int ux=std::max({q.l-x,x-q.r,0}),uy=std::max({q.t-y,y-q.b,0});
                int dd=ux*ux+uy*uy;
                if(dd<next){next=dd;second=i;}
                if(q.color!=a.color&&dd<otherBest){otherBest=dd;nextOther=i;}
            }
            auto access=[&](int i,int j){return i<0||j<0||i>=w||j>=h?-1:g[j][i];};
            int ox=(a.l+a.r)/2,oy=(a.t+a.b)/2;
            auto companion=[&](int idx){
                int bx=idx<0?-100:(objects[idx].l+objects[idx].r)/2;
                int by=idx<0?-100:(objects[idx].t+objects[idx].b)/2;
                add(idx<0?-1:objects[idx].color,idx==second?"second":"other");
                add(access(x+bx-ox,y+by-oy),"sameOffset");
                add(access(ox+bx-x,oy+by-y),"halfTurn");
                add(access(ox+by-y,oy+x-bx),"quarter");
                add(access(x-oy+by,y+ox-bx),"shiftQuarter");
                add(access(bx,y),"otherColumn");
                add(access(x,by),"otherRow");
            };
            companion(second);
            companion(nextOther);
            int nearPixel=-1, pixelDist=10000, nearForeign=-1,foreignDist=10000;
            for(auto [i,j]:a.points){
                int d=(x-i)*(x-i)+(y-j)*(y-j);
                if(d<pixelDist){pixelDist=d;nearPixel=g[j][i];}
                if(g[j][i]!=g[y][x]&&d<foreignDist){foreignDist=d;nearForeign=g[j][i];}
            }
            add(nearPixel,"closestPixel");
            add(nearForeign,"differentPixel");
            add(cell(l+(v-t),b-(u-l)),"cw");
            add(cell(r-(v-t),t+(u-l)),"ccw");
            add(cell(l+(v-t),t+(u-l)),"diagonalCopy");
            add(cell(r-(v-t),b-(u-l)),"antiCopy");
            add(cell(l-1,v),"leftMargin");add(cell(r+1,v),"rightMargin");
            add(cell(u,t-1),"topMargin");add(cell(u,b+1),"bottomMargin");
            add(cell((l+r)/2,t-1),"topMarker");add(cell((l+r)/2,b+1),"bottomMarker");
            add(cell(l-1,(t+b)/2),"leftMarker");add(cell(r+1,(t+b)/2),"rightMarker");
            for(int k=0;k<10;++k){z.push_back(k);if(first)s.names.push_back("literal"+std::to_string(k));}
            s.actions=int(z.size());
            add(g[y][x]==bg,"empty");
            add(g[y][x]==a.color,"belongs");
            add(l<=u&&u<=r,"inX");add(t<=v&&v<=b,"inY");
            add(u<=r,"beforeR");add(v<=b,"beforeB");add(u>=l,"afterL");add(v>=t,"afterT");
            add(du<=0,"leftHalf");add(dv<=0,"topHalf");
            add(dx+dy<=sx,"diamondX");add(dx+dy<=sy,"diamondY");
            add(dx==dy,"diagonal");add(dx==0,"midX");add(dy==0,"midY");
            add(dx<=sy,"crossX");add(dy<=sx,"crossY");
            add(ex==0||ey==0,"side");
            add(dx+dy-sx,"gapX");add(dx+dy-sy,"gapY");
            add(std::max(ex,ey),"ring");add(std::min(ex,ey),"near");
            add(dx,"absX");add(dy,"absY");add(ex,"outsideX");add(ey,"outsideY");
            add(du,"relativeX");add(dv,"relativeY");
            add(u-l,"fromL");add(v-t,"fromT");add(r-u,"fromR");add(b-v,"fromB");
            add(owners.size()>1,"tie");
            add(sx,"spanX");add(sy,"spanY");
            add(int(a.points.size())==largest,"big");add(int(a.points.size())==smallest,"small");
            add(int(a.points.size())==(sx+1)*(sy+1),"solid");
            add((u+v-l-t)%2==0,"parity");
            add((du+dv)/2,"sum");add((du-dv)/2,"delta");
            add(l==0||r==ww-1||t==0||b==hh-1,"edge");
            const Region& q=second>=0?objects[second]:a;
            add(second>=0,"hasSecond");
            add(q.color==a.color,"sameColor");
            add(q.l<=x&&x<=q.r,"otherX");
            add(q.t<=y&&y<=q.b,"otherY");
            add(q.l==a.l||q.t==a.t,"aligned");
            add(q.points.size()==a.points.size(),"sameSize");
            add(q.points.size()>a.points.size(),"larger");
            add(q.r-q.l==a.r-a.l&&q.b-q.t==a.b-a.t,"sameBox");
            add(next==best,"equalDistance");
            add(q.r<a.l||q.l>a.r,"separateX");
            add(q.b<a.t||q.t>a.b,"separateY");
            add(std::min(5,pixelDist),"nearestGap");
            add(std::min(5,foreignDist),"foreignGap");
            add(g[y][x]==nearPixel,"onShape");
            add(std::min(dx,dy),"minor");
            add(std::max(dx,dy),"major");
            add(dx+dy,"manhattan");
            add(dx<=dy,"sector");
            add(ex==ey,"cornerRay");
            add(ex<=ey,"nearSide");
            s.values.push_back(std::move(z));
            s.demo.push_back(demo);
            s.desired.push_back(out.empty()?-1:out[y][x]);
        }
        return true;
    }
};

std::optional<Grid> field(const Program& p,const Grid& g,Frame frame){
    Projection pr;
    if(!pr.append(g,{},0,frame))return {};
    Grid out=g;
    size_t i=0;
    for(auto& row:out)for(int& c:row){
        auto& r=pr.s.values[i++];
        for(auto& clause:p){
            int v=clause.predict(r);
            if(v<0||v==r[0])continue;
            if(c!=r[0]&&c!=v)return {};
            c=v;
        }
    }
    return out;
}

void fields(const Pairs& pairs,std::vector<script::CandidateProgram>& result){
    std::set<std::string> seen;
    std::set<size_t> covered;
    for(int mode=0;mode<4;++mode)for(int axis:{0,1,2})for(bool fold:{false,true}){
        if(axis==2&&!fold)continue;
        Frame f{mode,axis,fold};
        Projection pr;
        bool ok=true;
        size_t hash=0;
        for(size_t i=0;i<pairs.size();++i)
            if(!pr.append(pairs[i].first,pairs[i].second,int(i),f)){ok=false;break;}
        if(!ok)continue;
        for(auto& row:pr.s.values)for(int v:row)hash=hash*1000003+v+100;
        if(!covered.insert(hash).second)continue;
        auto p=fit(pr.s,0,false);
        if(!p)continue;
        auto text=describe(*p,pr.s);
        if(!seen.insert(text).second)continue;
        text="field("+std::to_string(mode)+","+std::to_string(axis)+","+std::to_string(fold)+") "+text;
        double cost=3+fold+(axis!=0);
        for(auto& c:*p)cost+=1+c.tests.size();
        result.push_back({text,cost,[program=*p,f](const Grid& g){return field(program,g,f);}});
    }
}

struct Size {
    int w,h;
    bool operator==(const Size&) const = default;
};

using Dimensions=std::map<std::string,Size>;

Dimensions dimensions(const Grid& g){
    int w=int(g[0].size()),h=int(g.size()),bg=background(g);
    Dimensions result;
    std::array<int,10> freq{};
    for(auto& r:g)for(int c:r)++freq[c];
    int colors=int(std::count_if(freq.begin(),freq.end(),[](int c){return c>0;}));
    int fg=w*h-freq[bg];
    auto add=[&](std::string key,int x,int y){
        if(x>0&&y>0&&x<=30&&y<=30)result[key]={x,y};
    };
    add("transpose",h,w);
    for(auto [name,k]:std::map<std::string,int>{{"colors",colors},{"inks",colors-1},{"area",fg},{"width",w},{"height",h}}){
        add(name+" squared",k,k);
        add(name+" copies",k*w,k*h);
        add(name+" layers",2*k-1,2*k-1);
        add(name+" bands",k*w,h);
    }
    for(int k=1;k<=6;++k){
        auto id=std::to_string(k);
        add("scale"+id,w*k,h*k);
        add("repeatX"+id,w*k,h);add("repeatY"+id,w,h*k);
        add("pad"+id,w+2*k,h+2*k);
        add("inner"+id,w-2*k,h-2*k);
        if(w%k==0&&h%k==0)add("reduce"+id,w/k,h/k);
        if((w+1)%k==0&&(h+1)%k==0)add("spaced"+id,(w+1)/k-1,(h+1)/k-1);
        if((w+1)%k==0)add("panelX"+id,(w+1)/k-1,h);
        if((h+1)%k==0)add("panelY"+id,w,(h+1)/k-1);
    }
    for(int m=0;m<4;++m){
        auto groups=regions(g,bg,m);
        if(groups.empty())continue;
        int n=int(groups.size());
        std::string id="parse"+std::to_string(m);
        add(id+" count",n,n);
        add(id+" layers",2*n-1,2*n-1);
        for(auto& a:groups){
            int x=a.r-a.l+1,y=a.b-a.t+1;
            if(!result.contains(id+" max")||x*y>result[id+" max"].w*result[id+" max"].h)add(id+" max",x,y);
            if(!result.contains(id+" min")||x*y<result[id+" min"].w*result[id+" min"].h)add(id+" min",x,y);
        }
    }
    return result;
}

void canvasSamples(Samples& s,const Grid& g,Size size,const Grid& out,int demo){
    int w=int(g[0].size()),h=int(g.size()),bg=background(g);
    auto [W,H]=size;
    auto read=[&](int x,int y){return x<0||y<0||x>=w||y>=h?-1:g[y][x];};
    std::vector<Region> layers;
    for(int m:{3,2,0}){
        auto groups=regions(g,bg,m);
        std::stable_sort(groups.begin(),groups.end(),[](auto& a,auto& b){
            return (a.r-a.l+1)*(a.b-a.t+1)>(b.r-b.l+1)*(b.b-b.t+1);
        });
        for(int i=0;i<5;++i){
            if(i<int(groups.size()))layers.push_back(std::move(groups[i]));
            else layers.push_back({-50,-50,-50,-50,-1,{}});
        }
    }
    std::array<int,10> freq{};
    for(auto& row:g)for(int c:row)++freq[c];
    std::array<int,10> rank{0,1,2,3,4,5,6,7,8,9};
    std::stable_sort(rank.begin(),rank.end(),[&](int a,int b){return freq[a]>freq[b];});
    for(int y=0;y<H;++y)for(int x=0;x<W;++x){
        Row r;
        bool first=s.values.empty();
        auto add=[&](int v,const char* name,int i=-1){
            r.push_back(v);
            if(first)s.names.push_back(std::string(name)+(i<0?"":std::to_string(i)));
        };
        int a=x*w/W,b=y*h/H,u=x%w,v=y%h,ix=x/w,iy=y/h;
        int dx=std::max(1,W/w),dy=std::max(1,H/h);
        int mx=x%dx,my=y%dy;
        add(-1,"blank");
        add(bg,"bg");add(read(a,b),"parent");add(read(u,v),"tile");
        add(read(x,y),"origin");add(read(x+(w-W)/2,y+(h-H)/2),"center");
        add(read(x+w-W,y+h-H),"end");
        add(read(mx,my),"inside");add(read(ix,iy),"block");
        add(read(x*(w+1)/(W+1),y*(h+1)/(H+1)),"spaced");
        for(int k=0;k<8;++k){
            int x1=k&1?w-1-u:u,y1=k&2?h-1-v:v;
            add(k&4?read(y1,x1):read(x1,y1),"tileD",k);
            x1=k&1?w-1-a:a;y1=k&2?h-1-b:b;
            add(k&4?read(y1,x1):read(x1,y1),"parentD",k);
        }
        for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i){
            add(read(u+i,v+j),"neighbor",3*j+i+4);
            add(read((w+u+i)%w,(h+v+j)%h),"wrap",3*j+i+4);
        }
        for(int k=0;k<5;++k){
            add(read(x+k*(W+1),y),"panelX",k);
            add(read(x,y+k*(H+1)),"panelY",k);
            add(freq[rank[k]]?rank[k]:-1,"rank",k);
        }
        for(int k=0;k<int(layers.size());++k){
            auto& obj=layers[k];
            int sw=obj.r-obj.l+1,sh=obj.b-obj.t+1;
            add(x<sw&&y<sh?read(obj.l+x,obj.t+y):-1,"crop",k);
            add(read(obj.l+x*sw/W,obj.t+y*sh/H),"project",k);
            add(obj.color,"object",k);
        }
        for(int k=0;k<10;++k)add(k,"literal",k);
        s.actions=int(r.size());
        add(read(a,b)==bg,"emptyParent");add(read(u,v)==bg,"emptyTile");
        add(read(a,b)==read(u,v),"same");
        add(ix,"tileX");add(iy,"tileY");add(mx,"localX");add(my,"localY");
        add(ix%2,"oddX");add(iy%2,"oddY");
        add(x%2,"parityX");add(y%2,"parityY");
        add(x%(w+1)==w,"gapX");add(y%(h+1)==h,"gapY");
        add(std::min({x,y,W-1-x,H-1-y}),"layer");
        add(x==y,"diag");add(x+y==W-1,"anti");
        add(x==0||x==W-1,"side");add(y==0||y==H-1,"edge");
        add(x,"x");add(y,"y");
        s.values.push_back(std::move(r));
        s.demo.push_back(demo);
        s.desired.push_back(out.empty()?-1:out[y][x]);
    }
}

std::optional<Grid> renderCanvas(const Grid& g,Size size,int base,const Program& p){
    Samples s;
    canvasSamples(s,g,size,{},0);
    Grid out(size.h,Row(size.w));
    int i=0;
    for(auto& row:out)for(auto& c:row){
        auto& r=s.values[i++];
        c=r[0]=r[base];
        for(auto& clause:p){
            int v=clause.predict(r);
            if(v<0||v==r[0])continue;
            if(c!=r[0]&&c!=v)return {};
            c=v;
        }
        if(c<0)return {};
    }
    return out;
}

std::vector<script::CandidateProgram> canvases(const Pairs& pairs){
    Dimensions dims;
    Samples s;
    int i=0;
    for(auto& [g,out]:pairs){
        auto d=dimensions(g);
        Size size{int(out[0].size()),int(out.size())};
        d["constant"]=size;
        if(!i)dims=d;
        std::erase_if(dims,[&](auto& kv){return !d.contains(kv.first)||d.at(kv.first)!=size||(kv.first=="constant"&&kv.second!=size);});
        if(dims.empty())return {};
        canvasSamples(s,g,size,out,i++);
    }
    std::vector<std::pair<int,int>> ranked;
    std::set<Row> seen;
    for(int a=1;a<s.actions;++a){
        Row prediction;
        int matches=0;
        for(size_t j=0;j<s.values.size();++j){
            int v=s.values[j][a];
            prediction.push_back(v);matches+=v==s.desired[j];
        }
        if(matches&&seen.insert(prediction).second)ranked.emplace_back(-matches,a);
    }
    std::sort(ranked.begin(),ranked.end());
    std::vector<script::CandidateProgram> result;
    if(ranked.size()>6)ranked.resize(6);
    for(auto [neg,base]:ranked){
        if(result.size()>=4)break;
        for(auto& row:s.values)row[0]=row[base];
        auto program=-neg==int(s.values.size())?std::optional<Program>(Program{}):fit(s,0,false);
        if(!program)continue;
        double cost=5;
        for(auto& c:*program)cost+=1+c.tests.size();
        auto key=dims.begin()->first;
        if(key=="constant"&&dims.size()>1)key=std::next(dims.begin())->first;
        result.push_back({"canvas "+key+" base="+s.names[base]+" "+describe(*program,s),cost,
            [key,size=dims.begin()->second,base,p=*program](const Grid& g)->std::optional<Grid>{
                auto d=dimensions(g);
                if(key!="constant"&&!d.contains(key))return {};
                return renderCanvas(g,key=="constant"?size:d.at(key),base,p);
            }});
    }
    std::stable_sort(result.begin(),result.end(),[](auto& a,auto& b){return a.cost<b.cost;});
    return result;
}

using Point=std::pair<int,int>;
struct Window {
    int w,h;
    int mask,ink;
    bool wildcard;
};

std::optional<Grid> motif(const Grid& g,Window rule){
    int h=int(g.size()),w=int(g[0].size());
    int mask=rule.mask<0?background(g):rule.mask,ink=rule.ink;
    if(ink==mask)return {};
    int left=w,right=-1,top=h,bottom=-1;
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(g[y][x]==ink){
        left=std::min(left,x);right=std::max(right,x);top=std::min(top,y);bottom=std::max(bottom,y);
    }
    if(right<left||right-left>=rule.w||bottom-top>=rule.h)return {};
    std::optional<Grid> best;
    int support=0;
    for(int j=std::max(0,bottom-rule.h+1);j<=top&&j+rule.h<=h;++j)
        for(int i=std::max(0,right-rule.w+1);i<=left&&i+rule.w<=w;++i){
            std::vector<Point> keys,writes;
            for(int y=0;y<rule.h;++y)for(int x=0;x<rule.w;++x){
                int c=g[y+j][x+i];
                if(c==ink)writes.emplace_back(x,y);
                else if(c!=mask||!rule.wildcard)keys.emplace_back(x,y);
            }
            if(keys.size()<2)continue;
            Grid out=g;
            int copies=0;
            for(int y=0;y+rule.h<=h;++y)for(int x=0;x+rule.w<=w;++x){
                if(!std::all_of(keys.begin(),keys.end(),[&](Point p){auto [a,b]=p;return g[y+b][x+a]==g[j+b][i+a];}))continue;
                if(!std::all_of(writes.begin(),writes.end(),[&](Point p){return g[y+p.second][x+p.first]==mask;}))continue;
                for(auto [a,b]:writes)out[y+b][x+a]=ink;
                ++copies;
            }
            int score=copies*int(keys.size());
            if(!score)continue;
            if(score>support){support=score;best=out;}
            else if(score==support&&best!=out)best.reset();
        }
    return best;
}

struct Stencil {
    int base,mode;
    bool onlyBase;
    std::map<Point,int> paint;
};

std::optional<Grid> stencil(const Grid& g,const Stencil& rule){
    int bg=background(g);
    auto parts=regions(g,bg,rule.mode);
    Grid out=g;
    for(auto& obj:parts){
        int x0=(obj.l+obj.r)/2,y0=(obj.t+obj.b)/2;
        for(auto& [p,source]:rule.paint){
            int x=x0+p.first,y=y0+p.second;
            if(x<0||y<0||x>=int(g[0].size())||y>=int(g.size()))continue;
            if(rule.onlyBase&&g[y][x]!=rule.base)continue;
            int value=source==10?obj.color:source;
            if(g[y][x]!=out[y][x]&&out[y][x]!=value)return {};
            out[y][x]=value;
        }
    }
    return out;
}

void patterns(const Pairs& pairs,std::vector<script::CandidateProgram>& result){
    std::set<int> old,ink;
    for(auto& [g,out]:pairs)
        for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x)
            if(g[y][x]!=out[y][x]){old.insert(g[y][x]);ink.insert(out[y][x]);}
    if(old.size()!=1)return;
    int base=*old.begin();
    if(ink.size()==1){
        for(int n=2;n<=7;++n)for(bool wildcard:{false,true}){
            Window r{n,n,base,*ink.begin(),wildcard};
            if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return motif(p.first,r)==p.second;})){
                auto text="transfer "+std::to_string(n)+"x"+std::to_string(n)+" ink="+std::to_string(r.ink)+" mask="+std::to_string(base)+(wildcard?" sparse":"");
                result.push_back({text,double(n+2+wildcard),[r](auto& g){return motif(g,r);}});
                return;
            }
        }
    }
    for(int mode=0;mode<4;++mode){
        Stencil r{base,mode,true,{}};
        bool valid=true;
        for(auto& [g,out]:pairs){
            auto parts=regions(g,background(g),mode);
            if(parts.empty()){valid=false;break;}
            for(int y=0;y<int(g.size())&&valid;++y)for(int x=0;x<int(g[y].size());++x){
                if(g[y][x]==out[y][x])continue;
                Point key;
                int best=100000;
                for(auto& obj:parts){
                    int a=x-(obj.l+obj.r)/2,b=y-(obj.t+obj.b)/2;
                    if(a*a+b*b<best){key={a,b};best=a*a+b*b;}
                }
                if(best>100||r.paint.size()>64){valid=false;break;}
                auto [it,inserted]=r.paint.emplace(key,out[y][x]);
                if(!inserted&&it->second!=out[y][x]){valid=false;break;}
            }
        }
        if(!valid||r.paint.empty())continue;
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return stencil(p.first,r)==p.second;})){
            std::string text="transfer at centers parse="+std::to_string(mode)+" base="+std::to_string(base);
            for(auto& [k,c]:r.paint)text+=" ("+std::to_string(k.first)+","+std::to_string(k.second)+")="+std::to_string(c);
            result.push_back({text,4.0+r.paint.size(),[r](auto& g){return stencil(g,r);}});
            return;
        }
    }
}

struct Edge {
    int a,b;
    Row keys;
};
struct Network {
    Grid g;
    int bg,w,h;
    std::vector<Region> parts;
    std::vector<Edge> edges;
    Network(const Grid& grid,int mode) : g(grid),bg(background(g)),w(int(g.front().size())),h(int(g.size())),parts(regions(g,bg,mode)) {
        if(parts.size()<2||parts.size()>60)return;
        Row colors;
        for(auto& q:parts){
            int mask=0;
            for(auto [x,y]:q.points)mask|=1<<g[y][x];
            colors.push_back(mask);
        }
        auto distance=[](auto& p,auto& q){
            return std::max({0,p.l-q.r,q.l-p.r})+std::max({0,p.t-q.b,q.t-p.b});
        };
        for(int i=0;i<int(parts.size());++i){
            auto& p=parts[i];
            int near=1000,aligned=1000,large=1000,foreign=1000,unique=-1;
            for(int j=0;j<int(parts.size());++j)if(i!=j){
                auto& q=parts[j];
                int d=distance(p,q);
                near=std::min(near,d);
                if(q.points.size()>p.points.size()&&d<=large){unique=d==large?-1:j;large=d;}
                if(q.color!=p.color)foreign=std::min(foreign,d);
                if(p.l<=q.r&&q.l<=p.r||p.t<=q.b&&q.t<=p.b)aligned=std::min(aligned,d);
            }
            for(int j=0;j<int(parts.size());++j)if(i!=j){
                auto& q=parts[j];
                int d=distance(p,q);
                bool row=p.t<=q.b&&q.t<=p.b,col=p.l<=q.r&&q.l<=p.r;
                Row keys{p.color,q.color,p.color==q.color,p.points.size()==1,q.points.size()==1,
                    p.points.size()>q.points.size(),p.points.size()==q.points.size(),
                    d==near,(row||col)&&d==aligned,row,col,row||col,
                    (colors[i]&colors[j])!=0,std::popcount(unsigned(colors[i]))>1,std::popcount(unsigned(colors[j]))>1,
                    q.r-q.l==p.r-p.l&&q.b-q.t==p.b-p.t,
                    p.l+p.r==q.l+q.r,p.t+p.b==q.t+q.b,
                    p.r<q.l,p.b<q.t,q.r<p.l,q.b<p.t,
                    p.l==0||p.t==0||p.b==h-1||p.r==w-1,
                    q.l==0||q.t==0||q.b==h-1||q.r==w-1,
                    d==large&&q.points.size()>p.points.size(),j==unique,d==foreign&&q.color!=p.color};
                edges.push_back({i,j,std::move(keys)});
            }
        }
    }
};

enum class Motion { dock, match, center, pivot, mirror, bridge, line, link, tint, reflectAxis };
struct Change {
    Motion op;
    int pose;
    bool move;
    int ink;
    bool operator==(const Change&) const = default;
};

using Paint=std::vector<std::pair<int,int>>;

Paint edits(const Network& s,const Edge& edge,Change change){
    auto& p=s.parts[edge.a];auto& q=s.parts[edge.b];
    int ax=p.l+p.r,ay=p.t+p.b,bx=q.l+q.r,by=q.t+q.b;
    int dx=0,dy=0;
    auto op=change.op;
    int color=change.ink==-1?p.color:change.ink==-2?q.color:change.ink;
    Paint out;
    auto draw=[&](int x,int y,int c){
        if(x>=0&&y>=0&&x<s.w&&y<s.h&&s.g[y][x]!=c)out.emplace_back(y*s.w+x,c);
    };
    if(op==Motion::line||op==Motion::bridge||op==Motion::link){
        int x=ax/2,y=ay/2,u=bx/2,v=by/2;
        if(op==Motion::line||op==Motion::link){
            if(op==Motion::line&&x!=u&&y!=v&&std::abs(u-x)!=std::abs(v-y))return {};
            int mx=(u>x)-(u<x),my=(v>y)-(v<y);
            while(x!=u||y!=v){
                if(op==Motion::line){x+=mx;y+=my;}
                else if(x!=u)x+=mx;else y+=my;
                if(s.g[y][x]==s.bg)draw(x,y,color);
            }
        }else{
            for(int j=std::max(p.t,q.t);j<=std::min(p.b,q.b);++j)
                for(int i=std::min(p.r,q.r)+1;i<std::max(p.l,q.l);++i)
                    if(s.g[j][i]==s.bg)draw(i,j,color);
            for(int i=std::max(p.l,q.l);i<=std::min(p.r,q.r);++i)
                for(int j=std::min(p.b,q.b)+1;j<std::max(p.t,q.t);++j)
                    if(s.g[j][i]==s.bg)draw(i,j,color);
        }
        return out;
    }
    if(op==Motion::tint){
        for(auto [x,y]:p.points)draw(x,y,q.color);
        return out;
    }
    if(op==Motion::dock){
        if(p.r<q.l)dx=q.l-p.r-1;
        if(p.l>q.r)dx=q.r-p.l+1;
        if(p.b<q.t)dy=q.t-p.b-1;
        if(p.t>q.b)dy=q.b-p.t+1;
        if(change.pose==1)dy=0;
        if(change.pose==2)dx=0;
        if(!dx&&!dy)return {};
    }else if(op==Motion::match){
        int n=0;
        for(auto [x,y]:p.points)for(auto [u,v]:q.points)if(s.g[y][x]==s.g[v][u]){
            ax=2*x;ay=2*y;bx=2*u;by=2*v;
            if(++n>1)return {};
        }
        if(!n)return {};
        if(change.ink==-3){bx+=2*((ax>p.l+p.r)-(ax<p.l+p.r));by+=2*((ay>p.t+p.b)-(ay<p.t+p.b));}
        if(change.ink==-4){
            int tx=0,ty=0;
            for(auto [x,y]:p.points)if(std::abs(2*x-ax)+std::abs(2*y-ay)==2){
                tx+=2*x-ax;ty+=2*y-ay;
            }
            bx-=tx;by-=ty;
        }
    }else if(op==Motion::pivot){ax=bx;ay=by;}
    else if(op==Motion::mirror){
        if(change.pose==1)bx=ax;
        if(change.pose==2)by=ay;
    }
    Row dest;
    for(auto [x,y]:p.points){
        int i=x+dx,j=y+dy;
        if(op==Motion::mirror){i=x+bx-ax;j=y+by-ay;}
        else if(op==Motion::reflectAxis){
            if(q.l==q.r)i=bx-x;
            else if(q.t==q.b)j=by-y;
            else if(q.r-q.l==q.b-q.t){
                int sign=s.g[q.t][q.l]==q.color?1:-1;
                i=(bx+sign*(2*y-by))/2;j=(by+sign*(2*x-bx))/2;
            }else return {};
        }else if(op!=Motion::dock){
            int a=2*x-ax,b=2*y-ay;
            if(change.pose&4)std::swap(a,b);
            if(change.pose&1)a=-a;
            if(change.pose&2)b=-b;
            if((a+bx)%2||(b+by)%2)return {};
            i=(a+bx)/2;j=(b+by)/2;
        }
        if(i<0||j<0||i>=s.w||j>=s.h)return {};
        if(change.move)dest.push_back(j*s.w+i);
        draw(i,j,change.ink<0?s.g[y][x]:color);
    }
    if(change.move){
        for(auto [x,y]:p.points){
            int id=y*s.w+x;
            if(std::find(dest.begin(),dest.end(),id)==dest.end())draw(x,y,s.bg);
        }
    }
    return out;
}
struct Relation {
    int mode;
    Change change;
    std::vector<std::pair<int,int>> tests;
};

std::optional<Grid> perform(const Grid& grid,const Relation& rule){
    Network net(grid,rule.mode);
    Grid out=grid;
    Row clear;
    for(auto& edge:net.edges){
        bool active=true;
        for(auto [i,k]:rule.tests)if(edge.keys[i]!=k)active=false;
        if(!active)continue;
        for(auto [id,c]:edits(net,edge,rule.change)){
            int y=id/net.w,x=id%net.w;
            if(c==net.bg&&rule.change.move){clear.push_back(id);continue;}
            if(out[y][x]!=grid[y][x]&&out[y][x]!=c)return {};
            out[y][x]=c;
        }
    }
    for(int id:clear)if(out[id/net.w][id%net.w]==grid[id/net.w][id%net.w])out[id/net.w][id%net.w]=net.bg;
    return out;
}

void motions(const Pairs& pairs,std::vector<script::CandidateProgram>& result){
    std::set<int> inks;
    for(auto& [g,out]:pairs)for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x)
        if(g[y][x]!=out[y][x])inks.insert(out[y][x]);
    std::vector<Change> ops;
    for(bool move:{false,true}){
        for(int k=0;k<8;++k){
            for(auto op:{Motion::match,Motion::center,Motion::pivot})
                ops.push_back({op,k,move,-1});
            if(k<3){
                ops.push_back({Motion::dock,k,move,-1});
                ops.push_back({Motion::mirror,k,move,-1});
            }
        }
        ops.push_back({Motion::reflectAxis,0,move,-1});
        ops.push_back({Motion::match,0,move,-4});
    }
    ops.push_back({Motion::tint,0,false,-2});
    for(auto op:{Motion::line,Motion::bridge,Motion::link}){
        ops.push_back({op,0,false,-1});
        if(inks.size()==1)ops.push_back({op,0,false,*inks.begin()});
    }
    for(int mode:{0,1,2,3,4}){
        std::vector<Network> scenes;
        for(auto& [g,out]:pairs)scenes.emplace_back(g,mode);
        if(std::any_of(scenes.begin(),scenes.end(),[](auto& s){return s.edges.empty();}))continue;
        for(auto op:ops){
            std::vector<const Row*> rows;
            std::vector<Row> hits;
            bool failed=false;
            for(size_t d=0;d<scenes.size();++d){
                auto& s=scenes[d];auto& goal=pairs[d].second;
                std::vector<bool> reached(s.w*s.h);
                for(auto& edge:s.edges){
                    auto pixels=edits(s,edge,op);
                    if(pixels.empty())continue;
                    Row ids;
                    for(auto [id,c]:pixels){
                        if(op.move&&c==s.bg&&goal[id/s.w][id%s.w]!=s.bg&&goal[id/s.w][id%s.w]!=s.g[id/s.w][id%s.w])continue;
                        if(goal[id/s.w][id%s.w]!=c){ids.clear();break;}
                        ids.push_back(id);
                    }
                    for(auto& id:ids){reached[id]=true;id+=int(d)*900;}
                    rows.push_back(&edge.keys);hits.push_back(std::move(ids));
                }
                for(int y=0;y<s.h;++y)for(int x=0;x<s.w;++x)
                    if(s.g[y][x]!=goal[y][x]&&!reached[y*s.w+x])failed=true;
                if(failed)break;
            }
            if(failed||hits.empty())continue;
            Relation rule{mode,op,{}};
            std::vector<int> counts(900*pairs.size());
            std::vector<bool> active(hits.size(),true);
            for(auto& hit:hits)for(int i:hit)++counts[i];
            for(int step=0;step<4;++step){
                int invalid=0;
                for(size_t i=0;i<rows.size();++i)if(active[i]&&hits[i].empty())++invalid;
                if(!invalid)break;
                std::pair<int,int> best{-1,-1};
                int maxGain=0;
                for(int j=0;j<int(rows[0]->size());++j){
                    std::set<int> values;
                    for(size_t i=0;i<rows.size();++i)if(active[i]&&!hits[i].empty())values.insert((*rows[i])[j]);
                    for(int v:values){
                        auto remaining=counts;
                        int gain=0;
                        bool valid=true;
                        for(size_t i=0;i<rows.size()&&valid;++i)if(active[i]&&(*rows[i])[j]!=v){
                            if(hits[i].empty())++gain;
                            for(int id:hits[i])if(--remaining[id]==0)valid=false;
                        }
                        if(valid&&gain>maxGain){maxGain=gain;best={j,v};}
                    }
                }
                if(!maxGain){failed=true;break;}
                rule.tests.push_back(best);
                for(size_t i=0;i<rows.size();++i)if(active[i]&&(*rows[i])[best.first]!=best.second){
                    active[i]=false;for(int id:hits[i])--counts[id];
                }
            }
            if(failed)continue;
            if(!std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return perform(p.first,rule)==p.second;}))continue;
            const char* names[]={"dock","match","center","pivot","align","bridge","line","link","tint","reflectAxis"};
            const char* attr[]={"source","target","same","pointA","pointB","bigger","equalArea","nearest","nearestAligned","row","col","aligned","share","multiA","multiB","sameBox","sameX","sameY","left","above","right","below","edgeA","edgeB","nearestLarger","uniqueLarger","nearestDifferent"};
            auto text="relation "+std::string(names[int(op.op)])+" parse="+std::to_string(mode)+" pose="+std::to_string(op.pose)+" ink="+std::to_string(op.ink)+(op.move?" move":" copy");
            for(auto [j,k]:rule.tests)text+=" "+std::string(attr[j])+"="+std::to_string(k);
            result.push_back({text,4.0+rule.tests.size()+op.move,[rule](const Grid& g){return perform(g,rule);}});
            if(result.size()>24)return;
        }
    }
}

struct Wave {
    Row distance, owner;
    std::vector<unsigned> sources;
};

Wave spread(const Grid& g,int c,int conn,bool solid,int bg){
    int h=int(g.size()),w=int(g.front().size());
    Wave result{Row(w*h,999),Row(w*h,-1),std::vector<unsigned>(w*h)};
    Row queue;
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        int i=y*w+x;
        if(c<0?g[y][x]!=bg:g[y][x]==c){
            result.distance[i]=0;result.owner[i]=i;
            result.sources[i]=1u<<g[y][x];queue.push_back(i);
        }
    }
    for(size_t k=0;k<queue.size();++k){
        int i=queue[k],x=i%w,y=i/w;
        for(int b=std::max(0,y-1);b<=y+1&&b<h;++b)
            for(int a=std::max(0,x-1);a<=x+1&&a<w;++a){
                if(conn==4&&a!=x&&b!=y)continue;
                if(solid&&g[b][a]!=bg)continue;
                int j=b*w+a,d=result.distance[i]+1;
                if(d<result.distance[j]){
                    queue.push_back(j);result.distance[j]=d;
                    result.owner[j]=result.owner[i];
                }
                if(d==result.distance[j])result.sources[j]|=result.sources[i];
            }
    }
    return result;
}

void waveSamples(Samples& s,const Grid& g,const Grid& out,int demo,int conn){
    int bg=background(g),h=int(g.size()),w=int(g[0].size());
    Row freq(10),rank{0,1,2,3,4,5,6,7,8,9};
    for(auto& row:g)for(int c:row)++freq[c];
    std::stable_sort(rank.begin(),rank.end(),[&](int a,int b){return freq[a]>freq[b];});
    std::vector<Wave> waves;
    for(int c=0;c<10;++c){
        waves.push_back(spread(g,c,conn,false,bg));
        waves.push_back(spread(g,c,conn,true,bg));
    }
    auto nearest=spread(g,-1,conn,false,bg);
    Grid groups=g;
    for(auto& r:groups)for(int& c:r)c=-1;
    struct Area { int left,top,right,bottom,count;unsigned border; };
    std::vector<Area> areas;
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(groups[y][x]<0){
        Area a{x,y,x,y,0,0};
        Row q{y*w+x};
        groups[y][x]=int(areas.size());
        for(size_t k=0;k<q.size();++k){
            int i=q[k]%w,j=q[k]/w;
            a.left=std::min(i,a.left);a.right=std::max(i,a.right);
            a.top=std::min(j,a.top);a.bottom=std::max(j,a.bottom);++a.count;
            for(int b=std::max(0,j-1);b<=j+1&&b<h;++b)
                for(int u=std::max(0,i-1);u<=i+1&&u<w;++u){
                    if(conn==4&&u!=i&&b!=j)continue;
                    if(g[b][u]!=g[y][x]){a.border|=1u<<g[b][u];continue;}
                    if(groups[b][u]>=0)continue;
                    groups[b][u]=int(areas.size());q.push_back(b*w+u);
                }
        }
        areas.push_back(a);
    }
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        int pos=y*w+x,c=g[y][x];
        Row r;bool first=s.values.empty();
        auto add=[&](int v,const char* name,int i=-1){
            r.push_back(v);
            if(first)s.names.push_back(std::string(name)+(i<0?"":std::to_string(i)));
        };
        auto& a=areas[groups[y][x]];
        unsigned border=a.border&~(1u<<bg);
        add(c,"self");add(bg,"bg");
        add(std::has_single_bit(border)?std::countr_zero(border):-1,"boundary");
        int root=nearest.owner[pos];
        add(root<0?-1:g[root/w][root%w],"closest");
        add(g[(a.top+a.bottom)/2][(a.left+a.right)/2],"regionCenter");
        add(g[y][a.left+a.right-x],"flipX");add(g[a.top+a.bottom-y][x],"flipY");
        for(int i=1;i<=4;++i)add(freq[rank[i]]?rank[i]:-1,"rank",i);
        for(int k=0;k<10;++k)add(k,"literal",k);
        s.actions=int(r.size());
        add(c==bg,"empty");
        add(a.left==0||a.right==w-1||a.top==0||a.bottom==h-1,"open");
        add(a.count==1,"singleton");add(a.count==(a.right-a.left+1)*(a.bottom-a.top+1),"rectangle");
        add(std::popcount(a.border),"contacts");
        add(std::popcount(nearest.sources[pos]),"owners");
        add((x+y)%2,"parity");add(x%2,"xPhase");add(y%2,"yPhase");
        int d=nearest.distance[pos];
        add(std::min(d,6),"depth");add(d%2,"wavePhase");add(d%3,"waveThird");
        add(std::min({x-a.left,a.right-x,y-a.top,a.bottom-y}),"inset");
        for(int i=0;i<14;++i){
            int col=i<10?i:rank[i-9];
            auto& free=waves[2*col];auto& blocked=waves[2*col+1];
            int t=free.distance[pos],u=blocked.distance[pos];
            add(bool(a.border&(1u<<col)),"touch",i);
            add(t==d&&t!=999,"nearest",i);
            add(u<999,"reach",i);add(u==t,"direct",i);
            add(std::min(5,t),"distance",i);add(t%2,"phase",i);
            add(u%2,"travelPhase",i);
            int k=free.owner[pos];
            add(k>=0&&k/w==y,"row",i);add(k>=0&&k%w==x,"col",i);
            add(k>=0&&std::abs(k%w-x)==std::abs(k/w-y),"diagonal",i);
            add(k>=0&&std::abs(k%w-x)%2==0,"xWave",i);
            add(k>=0&&std::abs(k/w-y)%2==0,"yWave",i);
        }
        s.values.push_back(std::move(r));s.demo.push_back(demo);
        s.desired.push_back(out.empty()?-1:out[y][x]);
    }
}

void waves(const Pairs& pairs,std::vector<script::CandidateProgram>& result){
    for(int conn:{4,8}){
        Samples s;
        for(size_t i=0;i<pairs.size();++i)waveSamples(s,pairs[i].first,pairs[i].second,int(i),conn);
        auto p=fit(s,0,false);
        if(!p)continue;
        double cost=5;
        for(auto& c:*p)cost+=1+c.tests.size();
        result.push_back({"wave "+std::to_string(conn)+" "+describe(*p,s),cost,
            [program=*p,conn](const Grid& g)->std::optional<Grid>{
                Samples s;waveSamples(s,g,{},0,conn);
                Grid out=g;
                size_t i=0;
                for(auto& row:out)for(int& c:row){
                    auto& r=s.values[i++];
                    for(auto& clause:program){
                        int v=clause.predict(r);
                        if(v<0||v==r[0])continue;
                        if(c!=r[0]&&c!=v)return {};
                        c=v;
                    }
                }
                return out;
            }});
    }
}

struct Branch{
    int action=-1;
    Test split{};
    int yes=-1,no=-1;
};
struct Tree{
    std::vector<Branch> nodes;
    int predict(const Row& r)const{
        int k=0;
        while(nodes[k].action<0){
            auto& b=nodes[k];
            k=(r[b.split.feature]==b.split.value)==b.split.equal?b.yes:b.no;
        }
        return r[nodes[k].action];
    }
    std::string text(const Samples& s,int k=0)const{
        auto& b=nodes[k];
        if(b.action>=0)return s.names[b.action];
        return "("+s.names[b.split.feature]+(b.split.equal?"=":"!=")+std::to_string(b.split.value)+"?"+text(s,b.yes)+":"+text(s,b.no)+")";
    }
};
struct Splitter {
    std::vector<Condition> tests;
    std::vector<std::pair<int,Bits>> actions;
    Tree tree;
    std::vector<Bits> examples;
    explicit Splitter(const Samples& s):tests(conditions(s)){
        std::set<std::vector<uint64_t>> seen;
        size_t n=s.values.size();
        examples.assign(1+s.demo.back(),Bits(n));
        for(size_t i=0;i<n;++i)examples[s.demo[i]].add(i);
        for(int f=0;f<s.actions;++f){
            Bits works(n);
            for(size_t i=0;i<n;++i)if(s.values[i][f]==s.desired[i])works.add(i);
            if(works.count()&&seen.insert(works.w).second)actions.emplace_back(f,std::move(works));
        }
    }
    int build(const Bits& domain,int depth,int budget){
        size_t mark=tree.nodes.size();
        int n=domain.count(),idx=int(mark);
        std::vector<std::pair<int,int>> ranked;
        for(int i=0;i<int(actions.size());++i){
            int h=domain.common(actions[i].second);
            if(h==n){tree.nodes.push_back({actions[i].first});return idx;}
            if(h>0)ranked.emplace_back(-h,i);
        }
        if(!depth||budget<2||ranked.size()<2)return -1;
        std::sort(ranked.begin(),ranked.end());
        if(ranked.size()>12)ranked.resize(12);
        std::vector<Bits> masks;
        for(auto [h,i]:ranked){
            masks.push_back(actions[i].second);
            masks.back().keep(domain);
        }
        std::vector<Bits> support=examples;
        for(auto& bits:support)bits.keep(domain);
        double best=-1;
        int choice=-1;
        for(int j=0;j<int(tests.size());++j){
            auto& cond=tests[j];
            if(!cond.test.equal)continue;
            int a=domain.common(cond.mask),b=n-a;
            if(a<2||b<2)continue;
            int l=0,r=0;
            for(size_t k=0;k<masks.size();++k){
                int v=cond.mask.common(masks[k]);
                l=std::max(l,v);
                r=std::max(r,-ranked[k].first-v);
            }
            double score=l+r+0.3*(double(l)*l/a+double(r)*r/b);
            if(score<=best)continue;
            int positive=0,negative=0;
            for(auto& bits:support){int k=bits.common(cond.mask);positive+=k>0;negative+=k<bits.count();}
            if(positive<std::min(2,int(examples.size()))||negative<std::min(2,int(examples.size())))continue;
            best=score;choice=j;
            if(l==a&&r==b)break;
        }
        if(choice<0)return -1;
        auto& cond=tests[choice];
        Bits left=domain,right=domain;
        left.keep(cond.mask);right.remove(cond.mask);
        tree.nodes.push_back({-1,cond.test});
        int yes=build(left,depth-1,budget-1);
        if(yes<0)return -1;
        int no=build(right,depth-1,budget-int((tree.nodes.size()-mark)/2));
        if(no<0)return -1;
        tree.nodes[mark].yes=yes;tree.nodes[mark].no=no;
        return idx;
    }
};

std::optional<Samples> combined(const Grid& g,const Grid& out,Frame f,int demo){
    Projection pr;
    if(!pr.append(g,out,demo,f))return {};
    Samples local,wave;
    local.append(g,out,demo);
    waveSamples(wave,g,out,demo,f.mode==1?8:4);
    Samples all;
    all.demo=std::move(local.demo);all.desired=std::move(local.desired);
    all.values.resize(all.demo.size());
    std::array<Samples*,3> src{&pr.s,&local,&wave};
    for(bool actions:{true,false})for(auto part:src){
        int l=actions?0:part->actions;
        int r=actions?part->actions:int(part->names.size());
        for(int i=l;i<r;++i)all.names.push_back(part->names[i]);
        for(size_t i=0;i<all.values.size();++i){
            auto& row=part->values[i];
            all.values[i].insert(all.values[i].end(),row.begin()+l,row.begin()+r);
        }
        if(actions)all.actions=int(all.names.size());
    }
    return all;
}

void trees(const Pairs& pairs,std::vector<script::CandidateProgram>& result){
    for(auto frame:std::array<Frame,5>{{{0,0,false},{1,1,false},{2,0,false},{3,0,false},{0,2,true}}}){
        Samples s;
        for(size_t i=0;i<pairs.size();++i){
            auto g=combined(pairs[i].first,pairs[i].second,frame,int(i));
            if(!g)return;
            s.names=g->names;s.actions=g->actions;
            s.values.insert(s.values.end(),std::make_move_iterator(g->values.begin()),std::make_move_iterator(g->values.end()));
            s.demo.insert(s.demo.end(),g->demo.begin(),g->demo.end());
            s.desired.insert(s.desired.end(),g->desired.begin(),g->desired.end());
        }
        Splitter solver(s);
        Bits domain(s.values.size());
        for(size_t i=0;i<s.values.size();++i)domain.add(i);
        if(solver.build(domain,5,6)<0)continue;
        auto& tree=solver.tree;
        std::string text="decision "+std::to_string(frame.mode)+"/"+std::to_string(frame.axis)+" "+tree.text(s);
        result.push_back({text,4.0+tree.nodes.size(),[tree,frame](const Grid& g)->std::optional<Grid>{
            auto s=combined(g,{},frame,0);if(!s)return {};
            Grid out=g;
            size_t i=0;
            for(auto& row:out)for(int& c:row){
                c=tree.predict(s->values[i++]);
                if(c<0)return {};
            }
            return out;
        }});
    }
}

struct Layout {
    Grid symbols;
    Grid owner;
    Grid restore(Grid grid,const Grid& next,bool fill)const{
        int h=int(symbols.size()),w=int(symbols.front().size());
        if(int(next.size())!=h||int(next[0].size())!=w)return {};
        for(size_t y=0;y<grid.size();++y)for(size_t x=0;x<grid[y].size();++x){
            int k=owner[y][x];
            if(k<0)continue;
            int c=next[k/w][k%w];
            if(fill||c!=symbols[k/w][k%w])grid[y][x]=c;
        }
        return grid;
    }
};

enum class Partition { Bands, Runs, Blocks, Shape, Objects, SepColor, Holes };

struct Lens {
    Partition kind;
    int k;
    std::optional<Layout> map(const Grid& g)const{
        int w=int(g[0].size()),h=int(g.size()),bg=background(g);
        Layout l{{},Grid(h,Row(w,-1))};
        int W=0,H=0;
        if(kind==Partition::Holes){
            Grid vis(h,Row(w,0));
            std::vector<Region> holes;
            constexpr int dx[]={1,0,-1,0},dy[]={0,1,0,-1};
            for(int y=0;y<h;++y)for(int x=0;x<w;++x){
                if(vis[y][x]||g[y][x]!=bg)continue;
                Region reg;
                reg.l=reg.r=x;reg.t=reg.b=y;
                bool edge=false;
                std::vector<Point> st{{x,y}};
                vis[y][x]=1;
                while(!st.empty()){
                    auto [ux,uy]=st.back();st.pop_back();
                    reg.points.push_back({ux,uy});
                    reg.l=std::min(reg.l,ux);reg.r=std::max(reg.r,ux);
                    reg.t=std::min(reg.t,uy);reg.b=std::max(reg.b,uy);
                    if(ux==0||uy==0||ux==w-1||uy==h-1)edge=true;
                    for(int d=0;d<4;++d){
                        int nx=ux+dx[d],ny=uy+dy[d];
                        if(nx>=0&&ny>=0&&nx<w&&ny<h&&!vis[ny][nx]&&g[ny][nx]==bg){
                            vis[ny][nx]=1;st.push_back({nx,ny});
                        }
                    }
                }
                if(!edge)holes.push_back(std::move(reg));
            }
            if(holes.size()<2)return {};
            std::set<int> xs,ys;
            for(auto& p:holes){xs.insert(p.l+p.r);ys.insert(p.t+p.b);}
            W=int(xs.size());H=int(ys.size());
            if(W*H>int(holes.size())*3||W>30||H>30)return {};
            Grid shape(H,Row(W,-1));
            for(auto& p:holes){
                int x=int(std::distance(xs.begin(),xs.find(p.l+p.r)));
                int y=int(std::distance(ys.begin(),ys.find(p.t+p.b)));
                if(shape[y][x]!=-1)return {};
                shape[y][x]=1;
                for(auto [u,v]:p.points)l.owner[v][u]=y*W+x;
            }
        }else if(kind==Partition::SepColor){
            int sep=-1;
            for(int c=0;c<10&&sep<0;++c){
                if(c==bg)continue;
                bool hasLine=false;
                for(int y=0;y<h&&!hasLine;++y)if(std::all_of(g[y].begin(),g[y].end(),[c](int v){return v==c;}))hasLine=true;
                for(int x=0;x<w&&!hasLine;++x){
                    bool all=true;
                    for(int y=0;y<h&&all;++y)if(g[y][x]!=c)all=false;
                    if(all)hasLine=true;
                }
                if(hasLine)sep=c;
            }
            if(sep<0)return {};
            auto sepLabels=[&](int n,int m,bool rows,int& count){
                Row ids(n,-1);
                auto at=[&](int i,int j){return rows?g[i][j]:g[j][i];};
                for(int i=0;i<n;++i){
                    bool isSep=true;
                    for(int j=0;j<m;++j)if(at(i,j)!=sep){isSep=false;break;}
                    if(isSep)continue;
                    bool carry=i>0&&ids[i-1]>=0;
                    ids[i]=carry?count-1:count++;
                }
                return ids;
            };
            auto yids=sepLabels(h,w,true,H),xids=sepLabels(w,h,false,W);
            for(int y=0;y<h;++y)for(int x=0;x<w;++x)
                if(yids[y]>=0&&xids[x]>=0)l.owner[y][x]=yids[y]*W+xids[x];
        }else if(kind==Partition::Shape||kind==Partition::Objects){
            auto parts=regions(g,bg,k);
            if(parts.size()<2)return {};
            std::set<int> xs,ys;
            for(auto& p:parts){xs.insert(p.l+p.r);ys.insert(p.t+p.b);}
            W=int(xs.size());H=int(ys.size());
            if(W*H>int(parts.size())*3||W>30||H>30)return {};
            Grid shape(H,Row(W,-1));
            for(auto& p:parts){
                int x=int(std::distance(xs.begin(),xs.find(p.l+p.r)));
                int y=int(std::distance(ys.begin(),ys.find(p.t+p.b)));
                if(shape[y][x]!=-1)return {};
                shape[y][x]=1;
                if(kind==Partition::Shape){
                    for(auto [u,v]:p.points)l.owner[v][u]=y*W+x;
                }else{
                    for(int j=p.t;j<=p.b;++j)for(int i=p.l;i<=p.r;++i){
                        if(l.owner[j][i]>=0)return {};
                        l.owner[j][i]=y*W+x;
                    }
                }
            }
        }else{
            auto labels=[&](int n,int m,bool rows,int& count){
                Row ids(n,-1);
                auto at=[&](int i,int j){return rows?g[i][j]:g[j][i];};
                for(int i=0;i<n;++i){
                    bool same=i>0,plain=true;
                    for(int j=0;j<m;++j){
                        if(i&&at(i,j)!=at(i-1,j))same=false;
                        if(at(i,j)!=at(i,0))plain=false;
                    }
                    if(kind==Partition::Bands&&plain&&(k==0||at(i,0)==bg))continue;
                    bool carry=kind==Partition::Runs?same:kind==Partition::Blocks?i%k!=0:i>0&&ids[i-1]>=0;
                    ids[i]=carry?count-1:count++;
                }
                return ids;
            };
            if(kind==Partition::Blocks&&(w%k||h%k))return {};
            auto yids=labels(h,w,true,H),xids=labels(w,h,false,W);
            for(int y=0;y<h;++y)for(int x=0;x<w;++x)
                if(yids[y]>=0&&xids[x]>=0)l.owner[y][x]=yids[y]*W+xids[x];
        }
        if(!W||!H||W*H<2||W*H>=w*h)return {};
        Row totals(10);
        std::vector<std::array<int,10>> hist(W*H);
        for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(l.owner[y][x]>=0){
            ++hist[l.owner[y][x]][g[y][x]];
            ++totals[g[y][x]];
        }
        int empty=int(std::max_element(totals.begin(),totals.end())-totals.begin());
        l.symbols.assign(H,Row(W,bg));
        for(int i=0;i<W*H;++i){
            auto& n=hist[i];
            int best=0;
            for(int c=0;c<10;++c)if(c!=empty&&n[c]>best){best=n[c];l.symbols[i/W][i%W]=c;}
            if(!best&&n[empty])l.symbols[i/W][i%W]=empty;
        }
        return l;
    }
};

std::optional<Grid> reduceTarget(const Grid& g,const Grid& goal,const Layout& l,bool fill){
    if(goal.size()!=g.size()||goal[0].size()!=g[0].size())return {};
    Grid small=l.symbols;
    int w=int(small[0].size());
    for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x){
        int k=l.owner[y][x];
        if(k<0)continue;
        if(fill||goal[y][x]!=g[y][x])small[k/w][k%w]=goal[y][x];
    }
    if(l.restore(g,small,fill)!=goal)return {};
    return small;
}

enum Family : unsigned { TreeModel=1, Flood=2, MotionModel=4, Pattern=8, Field=16, Local=32, Canvas=64, Hierarchy=128, OrbitPath=256, PhysicsTile=512, RelationalQuant=1024, InContext=2048, All=4095 };

using Candidates=std::vector<script::CandidateProgram>;
void hierarchy(const Pairs& pairs,Candidates& result){
    std::vector<Lens> lenses{{Partition::SepColor,0},{Partition::Bands,0},{Partition::Bands,1},{Partition::Runs,0},{Partition::Holes,0}};
    for(int k=2;k<=6;++k)lenses.push_back({Partition::Blocks,k});
    for(int m:{0,1,2,4}){
        lenses.push_back({Partition::Shape,m});
        lenses.push_back({Partition::Objects,m});
    }
    std::set<Pairs> seen;
    for(auto lens:lenses)for(int mode:{0,1,2}){
        Pairs small;
        for(auto& [g,out]:pairs){
            auto l=lens.map(g);
            if(!l)break;
            auto next=mode==2?std::optional<Grid>(out):reduceTarget(g,out,*l,mode==1);
            if(!next||next->size()!=l->symbols.size()||next->front().size()!=l->symbols.front().size())break;
            small.emplace_back(l->symbols,*next);
        }
        if(small.size()!=pairs.size()||!seen.insert(small).second)continue;
        Candidates options;
        if(std::all_of(small.begin(),small.end(),[](auto& p){return p.first==p.second;}))
            options.push_back({"identity",0,[](const Grid& g){return g;}});
        else{
            if(auto p=correspondence::solve(small))options.push_back(*p);
            motions(small,options);
            waves(small,options);
            patterns(small,options);
            auto s=observe(small,false);
            if(auto p=fit(s,0,false))options.push_back({describe(*p,s),3.0+p->size(),[program=*p](auto& g){return applyRules(program,g);}});
            else if(auto p1=fit(s,1,false))options.push_back({describe(*p1,s),3.5+p1->size(),[program=*p1](auto& g){return applyRules(program,g);}});
            if(auto pg=grow(small,false);pg&&replay(*pg,small,false,true))
                options.push_back({describe(*pg,s)+" repeat",4.0+pg->size(),[program=*pg](auto& g){return iterate(program,g,false,true);}});
            if(options.empty()&&small[0].first.size()*small[0].first[0].size()<100)fields(small,options);
        }
        const char* names[]={"bands","runs","blocks","shape","objects","sepcolor","holes"};
        for(auto& p:options){
            std::string text=std::string(names[int(lens.kind)])+std::to_string(lens.k)+" mode="+std::to_string(mode)+" "+p.text;
            result.push_back({"lift "+text,p.cost+4,[lens,mode,predict=p.predict](const Grid& g)->std::optional<Grid>{
                auto l=lens.map(g);if(!l)return {};
                auto next=predict(l->symbols);if(!next)return {};
                if(mode==2)return next;
                auto canvas=l->restore(g,*next,mode==1);
                if(canvas.empty())return {};
                return canvas;
            }});
        }
    }
}

unsigned family(const std::string& name){
    if(name.starts_with("incontext "))return InContext;
    if(name.starts_with("rel "))return RelationalQuant;
    if(name.starts_with("phys")||name.starts_with("tile"))return PhysicsTile;
    if(name.starts_with("orbit")||name.starts_with("path"))return OrbitPath;
    if(name.starts_with("lift"))return Hierarchy;
    if(name.starts_with("decision"))return TreeModel;
    if(name.starts_with("wave"))return Flood;
    if(name.starts_with("relation"))return MotionModel;
    if(name.starts_with("transfer"))return Pattern;
    if(name.starts_with("field"))return Field;
    if(name.starts_with("canvas"))return Canvas;
    return Local;
}

void orbitAndPath(const Pairs& pairs,Candidates& result){
    for(auto& [g,out]:pairs)if(g.size()!=out.size()||g[0].size()!=out[0].size())return;

    for(int mode:{0,4})for(bool bothDir:{false,true})for(bool stopObs:{false,true}){
        auto runOrbit=[mode,bothDir,stopObs](const Grid& g)->std::optional<Grid>{
            int h=int(g.size()),w=int(g[0].size()),bg=background(g);
            auto parts=regions(g,bg,mode);
            if(parts.size()<2||parts.size()>40)return {};
            auto normPts=[](const Region& r){
                std::vector<Point> pts;
                for(auto [x,y]:r.points)pts.push_back({x-r.l,y-r.t});
                std::sort(pts.begin(),pts.end());
                return pts;
            };
            std::vector<std::vector<Point>> masks;
            for(auto& r:parts)masks.push_back(normPts(r));
            Grid res=g;
            bool any=false;
            for(size_t i=0;i<parts.size();++i)for(size_t j=i+1;j<parts.size();++j){
                if(masks[i]!=masks[j])continue;
                int dx=parts[j].l-parts[i].l,dy=parts[j].t-parts[i].t;
                if(!dx&&!dy)continue;
                bool hasCloser=false;
                for(size_t k=0;k<parts.size();++k){
                    if(k==i||k==j||masks[k]!=masks[i])continue;
                    int kx=parts[k].l-parts[i].l,ky=parts[k].t-parts[i].t;
                    if(kx*dy==ky*dx&&kx*dx+ky*dy>0&&kx*dx+ky*dy<dx*dx+dy*dy){hasCloser=true;break;}
                }
                if(hasCloser)continue;
                auto stampRay=[&](const Region& base,int sx,int sy){
                    for(int step=1;step<=30;++step){
                        int ox=base.l+step*sx,oy=base.t+step*sy;
                        bool inBounds=false,hitObs=false;
                        for(auto [px,py]:base.points){
                            int nx=px-base.l+ox,ny=py-base.t+oy;
                            if(nx>=0&&ny>=0&&nx<w&&ny<h){
                                inBounds=true;
                                if(stopObs&&g[ny][nx]!=bg)hitObs=true;
                            }
                        }
                        if(!inBounds||hitObs)break;
                        for(auto [px,py]:base.points){
                            int nx=px-base.l+ox,ny=py-base.t+oy;
                            if(nx>=0&&ny>=0&&nx<w&&ny<h&&res[ny][nx]==bg){
                                res[ny][nx]=g[py][px];
                                any=true;
                            }
                        }
                    }
                };
                stampRay(parts[j],dx,dy);
                if(bothDir)stampRay(parts[i],-dx,-dy);
            }
            return any?std::optional<Grid>(res):std::nullopt;
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runOrbit(p.first)==p.second;})){
            result.push_back({"orbit extrapolate mode="+std::to_string(mode),3.2+bothDir*0.2+stopObs*0.2,runOrbit});
            return;
        }
    }

    for(int conn:{4,8})for(int tieOrder:{0,1})for(int colMode:{0,1}){
        int learnedCol=-1;
        if(colMode==1){
            int bg0=background(pairs[0].first);
            for(size_t y=0;y<pairs[0].first.size();++y)for(size_t x=0;x<pairs[0].first[0].size();++x)
                if(pairs[0].first[y][x]==bg0&&pairs[0].second[y][x]!=bg0)learnedCol=pairs[0].second[y][x];
            if(learnedCol<0)continue;
        }
        auto runPath=[conn,tieOrder,colMode,learnedCol](const Grid& g)->std::optional<Grid>{
            int h=int(g.size()),w=int(g[0].size()),bg=background(g);
            std::array<std::vector<Point>,10> singles;
            for(int y=0;y<h;++y)for(int x=0;x<w;++x){
                int c=g[y][x];
                if(c!=bg)singles[c].push_back({x,y});
            }
            Grid res=g;
            bool any=false;
            const int dx4[2][4]={{1,-1,0,0},{0,0,1,-1}};
            const int dy4[2][4]={{0,0,1,-1},{1,-1,0,0}};
            const int dx8[8]={1,-1,0,0,1,-1,1,-1},dy8[8]={0,0,1,-1,1,1,-1,-1};
            for(int c=0;c<10;++c){
                if(singles[c].size()!=2)continue;
                auto [sx,sy]=singles[c][0];
                auto [tx,ty]=singles[c][1];
                std::vector<int> dist(w*h,-1),prev(w*h,-1);
                std::vector<int> q{sy*w+sx};
                dist[sy*w+sx]=0;
                for(size_t qi=0;qi<q.size();++qi){
                    int u=q[qi],ux=u%w,uy=u/w;
                    if(ux==tx&&uy==ty)break;
                    for(int d=0;d<conn;++d){
                        int nx=ux+(conn==4?dx4[tieOrder][d]:dx8[d]);
                        int ny=uy+(conn==4?dy4[tieOrder][d]:dy8[d]);
                        if(nx<0||ny<0||nx>=w||ny>=h)continue;
                        int v=ny*w+nx;
                        if(dist[v]>=0)continue;
                        if(g[ny][nx]!=bg&&!(nx==tx&&ny==ty))continue;
                        dist[v]=dist[u]+1;
                        prev[v]=u;
                        q.push_back(v);
                    }
                }
                if(dist[ty*w+tx]<2)continue;
                int cur=prev[ty*w+tx];
                int paintCol=(colMode==1)?learnedCol:c;
                while(cur>=0&&cur!=sy*w+sx){
                    res[cur/w][cur%w]=paintCol;
                    any=true;
                    cur=prev[cur];
                }
            }
            return any?std::optional<Grid>(res):std::nullopt;
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runPath(p.first)==p.second;})){
            result.push_back({"path bfs("+std::to_string(conn)+")",3.3+0.1*colMode,runPath});
            return;
        }
    }

    for(int symKind=0;symKind<5;++symKind){
        auto runSym=[symKind](const Grid& g)->std::optional<Grid>{
            int h=int(g.size()),w=int(g[0].size()),bg=background(g);
            if(symKind<3){
                for(int axCol=0;axCol<10;++axCol){
                    if(axCol==bg)continue;
                    int ax=-1,ay=-1,cnt=0;
                    if(symKind==0){
                        for(int x=0;x<w;++x){
                            int k=0;
                            for(int y=0;y<h;++y)k+=(g[y][x]==axCol);
                            if(k>=h-1&&k>=3){ax=x;++cnt;}
                        }
                        if(cnt!=1)continue;
                    }else if(symKind==1){
                        for(int y=0;y<h;++y){
                            int k=0;
                            for(int x=0;x<w;++x)k+=(g[y][x]==axCol);
                            if(k>=w-1&&k>=3){ay=y;++cnt;}
                        }
                        if(cnt!=1)continue;
                    }else{
                        for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(g[y][x]==axCol){ax=x;ay=y;++cnt;}
                        if(cnt!=1)continue;
                    }
                    Grid res=g;
                    bool any=false,conflict=false;
                    for(int y=0;y<h&&!conflict;++y)for(int x=0;x<w&&!conflict;++x){
                        int c=g[y][x];
                        if(c==bg||c==axCol)continue;
                        int nx=(symKind==0||symKind==2)?(2*ax-x):x;
                        int ny=(symKind==1||symKind==2)?(2*ay-y):y;
                        if(nx<0||ny<0||nx>=w||ny>=h)continue;
                        if(res[ny][nx]==bg){res[ny][nx]=c;any=true;}
                        else if(res[ny][nx]!=c&&res[ny][nx]!=axCol)conflict=true;
                    }
                    if(any&&!conflict)return res;
                }
            }else{
                for(int axCol=0;axCol<10;++axCol){
                    if(axCol==bg)continue;
                    int ax=-1,ay=-1,cnt=0;
                    for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(g[y][x]==axCol){ax=x;ay=y;++cnt;}
                    if(cnt!=1)continue;
                    Grid res=g;
                    bool any=false,conflict=false;
                    for(int y=0;y<h&&!conflict;++y)for(int x=0;x<w&&!conflict;++x){
                        int c=g[y][x];
                        if(c==bg||c==axCol)continue;
                        int dx=x-ax,dy=y-ay;
                        std::array<Point,3> pts={{{ax-dy,ay+dx},{ax-dx,ay-dy},{ax+dy,ay-dx}}};
                        int lim=(symKind==3)?1:3;
                        for(int k=0;k<lim;++k){
                            auto [nx,ny]=pts[k];
                            if(nx<0||ny<0||nx>=w||ny>=h)continue;
                            if(res[ny][nx]==bg){res[ny][nx]=c;any=true;}
                            else if(res[ny][nx]!=c&&res[ny][nx]!=axCol)conflict=true;
                        }
                    }
                    if(any&&!conflict)return res;
                }
            }
            return {};
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runSym(p.first)==p.second;})){
            result.push_back({"orbit sym("+std::to_string(symKind)+")",3.1,runSym});
            return;
        }
    }
}

void tileDecode(const Pairs& pairs,Candidates& result){
    for(int sep:{0,1})for(int k:{3,2,4,5}){
        bool sameOk=true,sumOk=true;
        for(auto& [g,out]:pairs){
            int h=int(g.size()),w=int(g[0].size());
            int step=k+sep;
            if((h+sep)%step||(w+sep)%step){sameOk=sumOk=false;break;}
            int R=(h+sep)/step,C=(w+sep)/step;
            if(R*C<2){sameOk=sumOk=false;break;}
            if(int(out.size())!=h||int(out[0].size())!=w)sameOk=false;
            if(int(out.size())!=R||int(out[0].size())!=C)sumOk=false;
        }
        if(!sameOk&&!sumOk)continue;
        int step=k+sep;
        for(bool binMask:{false,true}){
            if(sameOk){
                std::map<Grid,Grid> tMap;
                bool ok=true,anyChg=false;
                for(auto& [g,out]:pairs){
                    int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                    int R=(h+sep)/step,C=(w+sep)/step;
                    for(int r=0;r<R&&ok;++r)for(int c=0;c<C&&ok;++c){
                        Grid kt(k,Row(k)),vt(k,Row(k));
                        for(int dy=0;dy<k;++dy)for(int dx=0;dx<k;++dx){
                            int v=g[r*step+dy][c*step+dx];
                            int ov=out[r*step+dy][c*step+dx];
                            kt[dy][dx]=binMask?(v!=bg?1:0):v;
                            vt[dy][dx]=ov;
                            if(v!=ov)anyChg=true;
                        }
                        auto [it,ins]=tMap.insert({kt,vt});
                        if(!ins&&it->second!=vt)ok=false;
                    }
                    if(sep==1&&ok){
                        for(int y=0;y<h&&ok;++y)for(int x=0;x<w&&ok;++x)
                            if((y%step==k||x%step==k)&&g[y][x]!=out[y][x])ok=false;
                    }
                }
                if(ok&&anyChg&&!tMap.empty()&&tMap.size()<=16){
                    auto runTile=[k,sep,step,binMask,tMap](const Grid& g)->std::optional<Grid>{
                        int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                        if((h+sep)%step||(w+sep)%step)return {};
                        int R=(h+sep)/step,C=(w+sep)/step;
                        Grid res=g;
                        for(int r=0;r<R;++r)for(int c=0;c<C;++c){
                            Grid kt(k,Row(k));
                            for(int dy=0;dy<k;++dy)for(int dx=0;dx<k;++dx){
                                int v=g[r*step+dy][c*step+dx];
                                kt[dy][dx]=binMask?(v!=bg?1:0):v;
                            }
                            auto it=tMap.find(kt);
                            if(it==tMap.end())return {};
                            for(int dy=0;dy<k;++dy)for(int dx=0;dx<k;++dx)res[r*step+dy][c*step+dx]=it->second[dy][dx];
                        }
                        return res;
                    };
                    result.push_back({"tile map("+std::to_string(k)+"x"+std::to_string(k)+(sep?" sep":"")+(binMask?" mask":"")+")",2.85+0.1*tMap.size(),runTile});
                    return;
                }
            }
            if(sumOk){
                std::map<Grid,int> sMap;
                bool ok=true;
                for(auto& [g,out]:pairs){
                    int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                    int R=(h+sep)/step,C=(w+sep)/step;
                    for(int r=0;r<R&&ok;++r)for(int c=0;c<C&&ok;++c){
                        Grid kt(k,Row(k));
                        for(int dy=0;dy<k;++dy)for(int dx=0;dx<k;++dx){
                            int v=g[r*step+dy][c*step+dx];
                            kt[dy][dx]=binMask?(v!=bg?1:0):v;
                        }
                        auto [it,ins]=sMap.insert({kt,out[r][c]});
                        if(!ins&&it->second!=out[r][c])ok=false;
                    }
                }
                if(ok&&!sMap.empty()&&sMap.size()<=16){
                    auto runSum=[k,sep,step,binMask,sMap](const Grid& g)->std::optional<Grid>{
                        int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                        if((h+sep)%step||(w+sep)%step)return {};
                        int R=(h+sep)/step,C=(w+sep)/step;
                        Grid res(R,Row(C,0));
                        for(int r=0;r<R;++r)for(int c=0;c<C;++c){
                            Grid kt(k,Row(k));
                            for(int dy=0;dy<k;++dy)for(int dx=0;dx<k;++dx){
                                int v=g[r*step+dy][c*step+dx];
                                kt[dy][dx]=binMask?(v!=bg?1:0):v;
                            }
                            auto it=sMap.find(kt);
                            if(it==sMap.end())return {};
                            res[r][c]=it->second;
                        }
                        return res;
                    };
                    result.push_back({"tile summary("+std::to_string(k)+"x"+std::to_string(k)+(sep?" sep":"")+(binMask?" mask":"")+")",2.85+0.1*sMap.size(),runSum});
                    return;
                }
            }
        }
    }
}

void physicsAndTiles(const Pairs& pairs,Candidates& result){
    for(auto& [g,out]:pairs)if(g.size()!=out.size()||g[0].size()!=out[0].size())return;

    for(bool rigid:{false,true}){
        auto runBorderGrav=[rigid](const Grid& g)->std::optional<Grid>{
            int h=int(g.size()),w=int(g[0].size()),bg=background(g);
            if(h<4||w<4)return {};
            auto lineCol=[&](bool row,int idx){
                int c=row?g[idx][0]:g[0][idx];
                if(c==bg)return -1;
                int n=row?w:h,match=0;
                for(int i=0;i<n;++i)match+=((row?g[idx][i]:g[i][idx])==c);
                return match>=n-2?c:-1;
            };
            int topC=lineCol(true,0),botC=lineCol(true,h-1),leftC=lineCol(false,0),rightC=lineCol(false,w-1);
            std::array<int,10> dirOf;
            dirOf.fill(-1);
            auto reg=[&](int col,int dir){
                if(col<0)return true;
                if(dirOf[col]>=0&&dirOf[col]!=dir)return false;
                dirOf[col]=dir;
                return true;
            };
            if(!reg(topC,0)||!reg(botC,1)||!reg(leftC,2)||!reg(rightC,3))return {};
            int active=(topC>=0)+(botC>=0)+(leftC>=0)+(rightC>=0);
            if(!active)return {};
            Grid res=g;
            int y0=topC>=0?1:0,y1=botC>=0?h-2:h-1;
            int x0=leftC>=0?1:0,x1=rightC>=0?w-2:w-1;
            for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x)if(dirOf[res[y][x]]>=0)res[y][x]=bg;
            bool any=false;
            if(!rigid){
                for(int x=x0;x<=x1;++x){
                    int nt=0,nb=0;
                    for(int y=y0;y<=y1;++y){
                        if(topC>=0&&g[y][x]==topC)++nt;
                        if(botC>=0&&g[y][x]==botC)++nb;
                    }
                    for(int k=0;k<nt&&y0+k<=y1;++k){res[y0+k][x]=topC;any=true;}
                    for(int k=0;k<nb&&y1-k>=y0;++k){res[y1-k][x]=botC;any=true;}
                }
                for(int y=y0;y<=y1;++y){
                    int nl=0,nr=0;
                    for(int x=x0;x<=x1;++x){
                        if(leftC>=0&&g[y][x]==leftC)++nl;
                        if(rightC>=0&&g[y][x]==rightC)++nr;
                    }
                    for(int k=0;k<nl&&x0+k<=x1;++k){res[y][x0+k]=leftC;any=true;}
                    for(int k=0;k<nr&&x1-k>=x0;++k){res[y][x1-k]=rightC;any=true;}
                }
            }else{
                Grid inner(h,Row(w,bg));
                for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x)inner[y][x]=g[y][x];
                auto parts=regions(inner,bg,1);
                const int dxs[]={0,0,-1,1},dys[]={-1,1,0,0};
                for(int dir=0;dir<4;++dir){
                    std::vector<Region> group;
                    for(auto& p:parts){
                        int col=inner[p.points[0].second][p.points[0].first];
                        if(dirOf[col]==dir)group.push_back(p);
                    }
                    std::sort(group.begin(),group.end(),[dir](const Region& a,const Region& b){
                        if(dir==0)return a.t<b.t;
                        if(dir==1)return a.b>b.b;
                        if(dir==2)return a.l<b.l;
                        return a.r>b.r;
                    });
                    Grid occ(h,Row(w,0));
                    for(auto& p:group){
                        int col=inner[p.points[0].second][p.points[0].first];
                        int sh=0;
                        while(true){
                            int ns=sh+1;
                            bool ok=true;
                            for(auto [x,y]:p.points){
                                int nx=x+ns*dxs[dir],ny=y+ns*dys[dir];
                                if(nx<x0||nx>x1||ny<y0||ny>y1||occ[ny][nx]){ok=false;break;}
                            }
                            if(!ok)break;
                            sh=ns;
                        }
                        if(sh>0)any=true;
                        for(auto [x,y]:p.points){
                            int nx=x+sh*dxs[dir],ny=y+sh*dys[dir];
                            occ[ny][nx]=1;
                            res[ny][nx]=col;
                        }
                    }
                }
            }
            return any?std::optional<Grid>(res):std::nullopt;
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runBorderGrav(p.first)==p.second;})){
            result.push_back({rigid?"phys border-gravity(rigid)":"phys border-gravity",2.8+0.1*rigid,runBorderGrav});
            return;
        }
    }

    for(int stride:{1,2})for(bool fillEdge:{false,true})for(int cornerMode:{0,1,2}){
        if(!fillEdge&&cornerMode>0)continue;
        auto runEmitter=[stride,fillEdge,cornerMode](const Grid& g)->std::optional<Grid>{
            int h=int(g.size()),w=int(g[0].size()),bg=background(g);
            auto parts=regions(g,bg,4);
            if(parts.empty()||parts.size()>20)return {};
            Grid res=g;
            std::array<int,4> edgeCol{-1,-1,-1,-1};
            bool any=false;
            const int dxs[]={1,-1,0,0},dys[]={0,0,1,-1};
            for(auto& p:parts){
                if(p.points.size()<4)continue;
                std::array<int,10> cnt{};
                for(auto [x,y]:p.points)++cnt[g[y][x]];
                int emCol=-1,emX=-1,emY=-1;
                for(int c=0;c<10;++c){
                    if(cnt[c]==1){
                        if(emCol>=0){emCol=-2;break;}
                        emCol=c;
                    }
                }
                if(emCol<0)continue;
                for(auto [x,y]:p.points)if(g[y][x]==emCol){emX=x;emY=y;}
                int bestDir=-1,openCnt=0;
                for(int d=0;d<4;++d){
                    int nx=emX+dxs[d],ny=emY+dys[d];
                    if(nx>=0&&ny>=0&&nx<w&&ny<h&&g[ny][nx]==bg){bestDir=d;++openCnt;}
                }
                if(openCnt!=1)continue;
                int dist=1;
                for(int nx=emX+dxs[bestDir],ny=emY+dys[bestDir];nx>=0&&ny>=0&&nx<w&&ny<h;nx+=dxs[bestDir],ny+=dys[bestDir],++dist){
                    if(g[ny][nx]!=bg)break;
                    if(stride==1||dist%stride==0){res[ny][nx]=emCol;any=true;}
                }
                if(fillEdge){
                    edgeCol[bestDir]=emCol;
                    any=true;
                }
            }
            if(!any)return {};
            if(fillEdge){
                if(edgeCol[0]>=0)for(int y=0;y<h;++y)res[y][w-1]=edgeCol[0];
                if(edgeCol[1]>=0)for(int y=0;y<h;++y)res[y][0]=edgeCol[1];
                if(edgeCol[2]>=0)for(int x=0;x<w;++x)res[h-1][x]=edgeCol[2];
                if(edgeCol[3]>=0)for(int x=0;x<w;++x)res[0][x]=edgeCol[3];
                if(cornerMode>0){
                    int cc=(cornerMode==2)?0:bg;
                    if(edgeCol[3]>=0&&edgeCol[1]>=0)res[0][0]=cc;
                    if(edgeCol[3]>=0&&edgeCol[0]>=0)res[0][w-1]=cc;
                    if(edgeCol[2]>=0&&edgeCol[1]>=0)res[h-1][0]=cc;
                    if(edgeCol[2]>=0&&edgeCol[0]>=0)res[h-1][w-1]=cc;
                }
            }
            return res;
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runEmitter(p.first)==p.second;})){
            result.push_back({"phys emitter-ray(s="+std::to_string(stride)+",c="+std::to_string(cornerMode)+")",3.0+0.1*fillEdge,runEmitter});
            return;
        }
    }

    for(int corner=0;corner<4;++corner)for(bool skipWall:{false,true})for(bool resetCorner:{true,false}){
        auto runCorner=[corner,skipWall,resetCorner](const Grid& g)->std::optional<Grid>{
            int h=int(g.size()),w=int(g[0].size());
            if(h<5||w<5)return {};
            for(int wallCol=0;wallCol<10;++wallCol){
                for(int py=3;py<=10&&py<=h;++py)for(int px=3;px<=10&&px<=w;++px){
                    int bestOy=-1,bestOx=-1,bestWall=-1,bestCav=-1;
                    for(int oy=0;oy<py;++oy)for(int ox=0;ox<px;++ox){
                        int sepTot=0,sepW=0,inTot=0,inW=0;
                        std::array<int,10> inHist{};
                        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
                            bool ry=(y%py==oy),rx=(x%px==ox);
                            if(ry&&rx)continue;
                            if(ry||rx){++sepTot;sepW+=(g[y][x]==wallCol);}
                            else{++inTot;inW+=(g[y][x]==wallCol);if(g[y][x]!=wallCol)++inHist[g[y][x]];}
                        }
                        int cavCol=-1,cavCnt=0;
                        for(int c=0;c<10;++c)if(inHist[c]>cavCnt){cavCnt=inHist[c];cavCol=c;}
                        if(cavCol>=0&&cavCnt*2>=inTot&&sepTot>=4&&inTot>=4&&sepW*5>=sepTot*4&&inW*2<inTot&&sepW>bestWall){
                            bestWall=sepW;bestOy=oy;bestOx=ox;bestCav=cavCol;
                        }
                    }
                    if(bestOy<0||bestCav<0)continue;
                    Grid res=g;
                    bool any=false;
                    int syDir=(corner<2)?1:-1,sxDir=(corner%2==0)?1:-1;
                    for(int sy=bestOy;sy<h;sy+=py)for(int sx=bestOx;sx<w;sx+=px){
                        int mc=g[sy][sx];
                        if((skipWall&&mc==wallCol)||mc==bestCav)continue;
                        int y0=syDir>0?(sy+1):(sy-py+1),y1=syDir>0?(sy+py-1):(sy-1);
                        int x0=sxDir>0?(sx+1):(sx-px+1),x1=sxDir>0?(sx+px-1):(sx-1);
                        if(y0>=0&&x0>=0&&y1<h&&x1<w){
                            for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x)
                                if(g[y][x]==bestCav&&res[y][x]!=mc){res[y][x]=mc;any=true;}
                        }
                        if(resetCorner&&res[sy][sx]!=bestCav){res[sy][sx]=bestCav;any=true;}
                    }
                    if(any)return res;
                }
            }
            return {};
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runCorner(p.first)==p.second;})){
            result.push_back({"phys corner-panel("+std::to_string(corner)+")",3.0,runCorner});
            return;
        }
    }

    {
        bool bgOnlyPaint=true;
        int decCol=-1;
        for(size_t pi=0;pi<pairs.size()&&bgOnlyPaint;++pi){
            const auto& g=pairs[pi].first;
            const auto& out=pairs[pi].second;
            int bg=background(g);
            for(size_t y=0;y<g.size()&&bgOnlyPaint;++y)for(size_t x=0;x<g[y].size();++x){
                if(g[y][x]!=bg){
                    if(out[y][x]!=g[y][x]){bgOnlyPaint=false;break;}
                }else if(out[y][x]!=bg&&pi==0){
                    if(decCol<0)decCol=out[y][x];
                    else if(decCol!=out[y][x])decCol=-2;
                }
            }
        }
        if(bgOnlyPaint&&decCol>=0){
            for(int connMode:{0,1})for(int predKind:{0,1,2,3})for(int decKind:{0,2,1,3}){
                auto runDecor=[connMode,predKind,decKind,decCol](const Grid& g)->std::optional<Grid>{
                    int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                    auto shapes=regions(g,bg,connMode);
                    if(shapes.empty()||shapes.size()>40)return {};
                    Grid res=g;
                    bool any=false;
                    const int dx4[]={1,-1,0,0},dy4[]={0,0,1,-1};
                    for(auto& s:shapes){
                        int bw=s.r-s.l+1,bh=s.b-s.t+1;
                        bool isSolid=(int(s.points.size())==bw*bh);
                        bool isFrame=(bw>=3&&bh>=3&&int(s.points.size())==2*bw+2*bh-4);
                        if(isFrame){
                            for(auto [x,y]:s.points)if(x!=s.l&&x!=s.r&&y!=s.t&&y!=s.b){isFrame=false;break;}
                        }
                        int pw=bw+2,ph=bh+2;
                        Grid ext(ph,Row(pw,0));
                        for(auto [x,y]:s.points)ext[y-s.t+1][x-s.l+1]=1;
                        std::vector<Point> st{{0,0}};
                        ext[0][0]=2;
                        while(!st.empty()){
                            auto [ux,uy]=st.back();st.pop_back();
                            for(int d=0;d<4;++d){
                                int nx=ux+dx4[d],ny=uy+dy4[d];
                                if(nx>=0&&ny>=0&&nx<pw&&ny<ph&&ext[ny][nx]==0){
                                    ext[ny][nx]=2;st.push_back({nx,ny});
                                }
                            }
                        }
                        bool hasHole=false;
                        for(int py=0;py<ph&&!hasHole;++py)for(int px=0;px<pw;++px)if(ext[py][px]==0)hasHole=true;
                        bool match=false;
                        if(predKind==0)match=(bw==bh&&bw>=2&&(isSolid||isFrame));
                        else if(predKind==1)match=isFrame;
                        else if(predKind==2)match=(bw==bh&&bw>=2);
                        else match=hasHole;
                        if(!match)continue;
                        auto paint=[&](int x,int y){
                            if(x>=0&&y>=0&&x<w&&y<h&&g[y][x]==bg){
                                int lx=x-s.l+1,ly=y-s.t+1;
                                if(lx>=0&&ly>=0&&lx<pw&&ly<ph&&ext[ly][lx]!=2)return;
                                if(res[y][x]!=decCol){res[y][x]=decCol;any=true;}
                            }
                        };
                        if(decKind==0){
                            for(auto [x,y]:s.points)for(int d=0;d<4;++d)paint(x+dx4[d],y+dy4[d]);
                        }else if(decKind==1){
                            for(auto [x,y]:s.points)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)if(dx||dy)paint(x+dx,y+dy);
                        }else if(decKind==2){
                            for(auto [x,y]:std::array<Point,8>{{{s.l,s.t-1},{s.r,s.t-1},{s.l,s.b+1},{s.r,s.b+1},{s.l-1,s.t},{s.l-1,s.b},{s.r+1,s.t},{s.r+1,s.b}}})paint(x,y);
                        }else{
                            for(auto [x,y]:std::array<Point,4>{{{s.l-1,s.t-1},{s.r+1,s.t-1},{s.l-1,s.b+1},{s.r+1,s.b+1}}})paint(x,y);
                        }
                    }
                    return any?std::optional<Grid>(res):std::nullopt;
                };
                if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runDecor(p.first)==p.second;})){
                    result.push_back({"phys outer-decor(p="+std::to_string(predKind)+",d="+std::to_string(decKind)+")",3.05,runDecor});
                    break;
                }
            }
        }
        if(bgOnlyPaint){
            for(int wallConn:{4,8})for(int wallMode:{0,1})for(bool enclosedOnly:{false,true}){
                auto runSeedFlood=[wallConn,wallMode,enclosedOnly](const Grid& g)->std::optional<Grid>{
                    int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                    auto comps=regions(g,bg,wallConn==4?4:2);
                    if(comps.size()<2)return {};
                    size_t bestIdx=0;
                    for(size_t i=1;i<comps.size();++i)if(comps[i].points.size()>comps[bestIdx].points.size())bestIdx=i;
                    if(comps[bestIdx].points.size()<6)return {};
                    Grid isWall(h,Row(w,0));
                    int wallCnt=0,seedComp=0;
                    for(size_t i=0;i<comps.size();++i){
                        auto& c=comps[i];
                        int borders=(c.l==0)+(c.r==w-1)+(c.t==0)+(c.b==h-1);
                        bool wFlag=(wallMode==0)?(i==bestIdx):(c.points.size()>=6||borders>=2);
                        if(wFlag){
                            ++wallCnt;
                            for(auto [x,y]:c.points)isWall[y][x]=1;
                        }else ++seedComp;
                    }
                    if(!wallCnt||!seedComp)return {};
                    Grid vis(h,Row(w,0)),res=g;
                    const int dx4[]={1,-1,0,0},dy4[]={0,0,1,-1};
                    int numComp=0,filledComp=0,unfilledComp=0;
                    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
                        if(isWall[y][x]||vis[y][x])continue;
                        ++numComp;
                        std::vector<Point> cells,st{{x,y}};
                        vis[y][x]=1;
                        bool edge=false;
                        int seedCol=-1,seedPx=0;
                        while(!st.empty()){
                            auto [ux,uy]=st.back();st.pop_back();
                            cells.push_back({ux,uy});
                            if(ux==0||uy==0||ux==w-1||uy==h-1)edge=true;
                            int v=g[uy][ux];
                            if(v!=bg){
                                ++seedPx;
                                if(seedCol<0)seedCol=v;
                                else if(seedCol!=v)return {};
                            }
                            for(int d=0;d<4;++d){
                                int nx=ux+dx4[d],ny=uy+dy4[d];
                                if(nx>=0&&ny>=0&&nx<w&&ny<h&&!isWall[ny][nx]&&!vis[ny][nx]){
                                    vis[ny][nx]=1;st.push_back({nx,ny});
                                }
                            }
                        }
                        if(enclosedOnly&&edge){++unfilledComp;continue;}
                        if(seedCol>=0&&seedPx<int(cells.size())){
                            ++filledComp;
                            for(auto [cx,cy]:cells)res[cy][cx]=seedCol;
                        }else ++unfilledComp;
                    }
                    return (numComp>=2&&filledComp>=1&&unfilledComp>=1)?std::optional<Grid>(res):std::nullopt;
                };
                if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runSeedFlood(p.first)==p.second;})){
                    result.push_back({"phys region-seed-flood(w="+std::to_string(wallMode)+",enc="+std::to_string(enclosedOnly)+")",3.0,runSeedFlood});
                    return;
                }
            }
        }
    }

    for(int mode:{0,1,4}){
        auto runAttractMirror=[mode](const Grid& g)->std::optional<Grid>{
            int h=int(g.size()),w=int(g[0].size()),bg=background(g);
            auto parts=regions(g,bg,mode);
            if(parts.size()!=2)return {};
            for(int mi=0;mi<2;++mi){
                const auto& mv=parts[mi];
                const auto& tg=parts[1-mi];
                bool tgRect=int(tg.points.size())==(tg.r-tg.l+1)*(tg.b-tg.t+1);
                bool mvRect=int(mv.points.size())==(mv.r-mv.l+1)*(mv.b-mv.t+1);
                if(!tgRect||mvRect)continue;
                int dx=0,dy=0;
                if(mv.r<tg.l&&!(mv.b<tg.t||mv.t>tg.b))dx=1;
                else if(mv.l>tg.r&&!(mv.b<tg.t||mv.t>tg.b))dx=-1;
                else if(mv.b<tg.t&&!(mv.r<tg.l||mv.l>tg.r))dy=1;
                else if(mv.t>tg.b&&!(mv.r<tg.l||mv.l>tg.r))dy=-1;
                if(!dx&&!dy)continue;
                Grid tgMask(h,Row(w,0));
                for(auto [x,y]:tg.points)tgMask[y][x]=1;
                int shift=0;
                while(true){
                    int ns=shift+1;
                    bool ok=true;
                    for(auto [x,y]:mv.points){
                        int nx=x+ns*dx,ny=y+ns*dy;
                        if(nx<0||ny<0||nx>=w||ny>=h||tgMask[ny][nx]){ok=false;break;}
                    }
                    if(!ok)break;
                    shift=ns;
                }
                Grid res(h,Row(w,bg));
                for(auto [x,y]:mv.points)res[y+shift*dy][x+shift*dx]=g[y][x];
                int mCol=g[mv.points[0].second][mv.points[0].first];
                int tCol=g[tg.points[0].second][tg.points[0].first];
                int edgeX=dx>0?(mv.r+shift):dx<0?(mv.l-shift):0;
                int edgeY=dy>0?(mv.b+shift):dy<0?(mv.t-shift):0;
                bool okMirror=true;
                for(auto [x,y]:mv.points){
                    int mx=x+shift*dx,my=y+shift*dy;
                    int rx=dx>0?(2*edgeX+1-mx):dx<0?(2*edgeX-1-mx):mx;
                    int ry=dy>0?(2*edgeY+1-my):dy<0?(2*edgeY-1-my):my;
                    if(rx<0||ry<0||rx>=w||ry>=h){okMirror=false;break;}
                    res[ry][rx]=tCol;
                }
                (void)mCol;
                if(okMirror)return res;
            }
            return {};
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runAttractMirror(p.first)==p.second;})){
            result.push_back({"phys attract-mirror",3.1,runAttractMirror});
            return;
        }
    }
}

Candidates learn(const Pairs& pairs,unsigned use);

void relationalQuantifiers(const Pairs& pairs,Candidates& result){
    for(auto& [g,out]:pairs)if(g.size()!=out.size()||g[0].size()!=out[0].size())return;
    int bg0=background(pairs[0].first);

    {
        for(bool eraseTmpl:{true,false}){
            auto step1=[eraseTmpl](const Grid& g)->std::optional<Grid>{
                int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                auto parts=regions(g,bg,2);
                if(parts.size()<2)return {};
                std::array<bool,10> hasSingle{};
                for(auto& p:parts)if(p.points.size()==1)hasSingle[g[p.points[0].second][p.points[0].first]]=true;
                struct Tmpl{Region r;int ax,ay,aCol;};
                std::map<int,Tmpl> tmpls;
                std::vector<size_t> tmplIdx;
                for(size_t i=0;i<parts.size();++i){
                    if(parts[i].points.size()<2)continue;
                    std::array<int,10> cnt{};
                    for(auto [x,y]:parts[i].points)++cnt[g[y][x]];
                    int colors=0,aCol=-1;
                    for(int c=0;c<10;++c){
                        if(cnt[c]>0)++colors;
                        if(cnt[c]==1&&hasSingle[c])aCol=(aCol<0?c:-2);
                    }
                    if(colors<2||aCol<0)continue;
                    if(tmpls.contains(aCol))return {};
                    int ax=0,ay=0;
                    for(auto [x,y]:parts[i].points)if(g[y][x]==aCol){ax=x;ay=y;}
                    tmpls[aCol]={parts[i],ax,ay,aCol};
                    tmplIdx.push_back(i);
                }
                if(tmpls.empty())return {};
                Grid res=g;
                if(eraseTmpl)for(size_t idx:tmplIdx)for(auto [x,y]:parts[idx].points)res[y][x]=bg;
                int stamped=0;
                for(size_t i=0;i<parts.size();++i){
                    if(parts[i].points.size()!=1)continue;
                    auto [mx,my]=parts[i].points[0];
                    int mc=g[my][mx];
                    auto it=tmpls.find(mc);
                    if(it==tmpls.end())continue;
                    const auto& t=it->second;
                    for(auto [x,y]:t.r.points){
                        int nx=mx+(x-t.ax),ny=my+(y-t.ay);
                        if(nx>=0&&ny>=0&&nx<w&&ny<h)res[ny][nx]=g[y][x];
                    }
                    ++stamped;
                }
                if(!stamped)return {};
                return res;
            };
            bool allExact=true,allReduce=true;
            Pairs midPairs;
            for(auto& [g,out]:pairs){
                auto m=step1(g);
                if(!m){allExact=allReduce=false;break;}
                if(*m!=out)allExact=false;
                int oldD=0,newD=0;
                for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x){
                    oldD+=(g[y][x]!=out[y][x]);
                    newD+=((*m)[y][x]!=out[y][x]);
                }
                if(newD>=oldD)allReduce=false;
                midPairs.emplace_back(std::move(*m),out);
            }
            if(allExact){
                result.push_back({std::string("rel anchor-template")+(eraseTmpl?"(move)":"(copy)"),3.0,step1});
                return;
            }
            if(allReduce&&!midPairs.empty()){
                auto step2=learn(midPairs,Local|Flood|Pattern);
                if(!step2.empty()){
                    auto& b=step2.front();
                    result.push_back({std::string("rel anchor-template")+(eraseTmpl?"(move)":"(copy)")+" -> "+b.text,3.2+b.cost,
                        [step1,fn2=b.predict](const Grid& g)->std::optional<Grid>{
                            auto m=step1(g);
                            if(!m)return {};
                            return fn2(*m);
                        }});
                    return;
                }
            }
        }
    }

    {
        std::set<int> statCols;
        for(int c=0;c<10;++c){
            if(c==bg0)continue;
            bool inAll=true,unchanged=true;
            for(auto& [g,out]:pairs){
                bool seen=false;
                for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x){
                    if(g[y][x]==c){seen=true;if(out[y][x]!=c)unchanged=false;}
                    else if(out[y][x]==c)unchanged=false;
                }
                if(!seen)inAll=false;
            }
            if(inAll&&unchanged)statCols.insert(c);
        }

        for(int pCol:statCols){
            for(int tCol=0;tCol<10;++tCol){
                if(tCol==pCol)continue;
                bool hasT=true;
                int newCol=-1;
                for(auto& [g,out]:pairs){
                    int bg=background(g);
                    if(tCol==bg){hasT=false;break;}
                    bool seenT=false;
                    for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x){
                        if(g[y][x]==tCol)seenT=true;
                        if(out[y][x]!=g[y][x]&&out[y][x]!=bg)newCol=out[y][x];
                    }
                    if(!seenT)hasT=false;
                }
                if(!hasT)continue;
                std::vector<int> outCols{tCol};
                if(newCol>=0&&newCol!=tCol)outCols.push_back(newCol);
                bool solvedPivot=false;
                for(int oCol:outCols)for(int selMode:{2,0,1})for(int distMetric:{1,0,2})for(int rot=0;rot<4&&!solvedPivot;++rot)for(bool eraseOrig:{true,false}){
                    auto runPivot=[pCol,tCol,oCol,distMetric,selMode,rot,eraseOrig](const Grid& g)->std::optional<Grid>{
                        int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                        Grid pOnly(h,Row(w,bg));
                        std::vector<Point> tPts;
                        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
                            if(g[y][x]==pCol)pOnly[y][x]=pCol;
                            else if(g[y][x]==tCol)tPts.push_back({x,y});
                        }
                        auto pivots=regions(pOnly,bg,1);
                        if(pivots.empty()||tPts.empty())return {};
                        auto distTo=[&](const Region& pv,Point pt){
                            int best=1e9;
                            for(auto [px,py]:pv.points){
                                int dx=std::abs(px-pt.first),dy=std::abs(py-pt.second);
                                int d=distMetric==0?(dx*dx+dy*dy):distMetric==1?(dx+dy):std::max(dx,dy);
                                best=std::min(best,d);
                            }
                            return best;
                        };
                        std::vector<std::pair<size_t,size_t>> pairsPT;
                        if(selMode==2){
                            if(pivots.size()!=tPts.size()||pivots.size()>16)return {};
                            int n=int(pivots.size());
                            std::vector<int> u(n+1,0),v(n+1,0),p(n+1,0),way(n+1,0);
                            for(int i=1;i<=n;++i){
                                p[0]=i;
                                int j0=0;
                                std::vector<int> minv(n+1,1e9);
                                std::vector<char> used(n+1,0);
                                do{
                                    used[j0]=1;
                                    int i0=p[j0],delta=1e9,j1=0;
                                    for(int j=1;j<=n;++j)if(!used[j]){
                                        int cur=distTo(pivots[i0-1],tPts[j-1])-u[i0]-v[j];
                                        if(cur<minv[j]){minv[j]=cur;way[j]=j0;}
                                        if(minv[j]<delta){delta=minv[j];j1=j;}
                                    }
                                    for(int j=0;j<=n;++j){
                                        if(used[j]){u[p[j]]+=delta;v[j]-=delta;}
                                        else minv[j]-=delta;
                                    }
                                    j0=j1;
                                }while(p[j0]!=0);
                                do{
                                    int j1=way[j0];
                                    p[j0]=p[j1];
                                    j0=j1;
                                }while(j0);
                            }
                            for(int j=1;j<=n;++j)if(p[j]>0)pairsPT.push_back({size_t(p[j]-1),size_t(j-1)});
                        }else if(selMode==0){
                            for(size_t pi=0;pi<pivots.size();++pi){
                                int md=1e9;
                                for(auto pt:tPts)md=std::min(md,distTo(pivots[pi],pt));
                                for(size_t ti=0;ti<tPts.size();++ti)if(distTo(pivots[pi],tPts[ti])==md)pairsPT.push_back({pi,ti});
                            }
                        }else{
                            for(size_t ti=0;ti<tPts.size();++ti){
                                int md=1e9,cnt=0;size_t bestP=0;
                                for(size_t pi=0;pi<pivots.size();++pi){
                                    int d=distTo(pivots[pi],tPts[ti]);
                                    if(d<md){md=d;bestP=pi;cnt=1;}
                                    else if(d==md)++cnt;
                                }
                                if(cnt==1)pairsPT.push_back({bestP,ti});
                            }
                        }
                        if(pairsPT.empty())return {};
                        Grid res=g;
                        if(eraseOrig)for(auto [pi,ti]:pairsPT)res[tPts[ti].second][tPts[ti].first]=bg;
                        bool any=false;
                        for(auto [pi,ti]:pairsPT){
                            const auto& pv=pivots[pi];
                            int cx2=pv.l+pv.r,cy2=pv.t+pv.b;
                            int x2=2*tPts[ti].first,y2=2*tPts[ti].second;
                            int dx2=x2-cx2,dy2=y2-cy2;
                            int nx2=cx2,ny2=cy2;
                            if(rot==0){nx2=cx2-dy2;ny2=cy2+dx2;}
                            else if(rot==1){nx2=cx2+dy2;ny2=cy2-dx2;}
                            else if(rot==2){nx2=cx2-dx2;ny2=cy2-dy2;}
                            else{nx2=cx2-dx2;ny2=y2;}
                            if((nx2&1)||(ny2&1))continue;
                            int nx=nx2/2,ny=ny2/2;
                            any=true;
                            if(nx>=0&&ny>=0&&nx<w&&ny<h&&res[ny][nx]!=pCol)res[ny][nx]=oCol;
                        }
                        return any?std::optional<Grid>(res):std::nullopt;
                    };
                    if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runPivot(p.first)==p.second;})){
                        result.push_back({"rel multi-pivot-orbit(rot="+std::to_string(rot)+")",3.1,runPivot});
                        return;
                    }
                }
            }
        }

        for(int wCol:statCols){
            int hitCol=-1;
            bool samePosRecolor=true;
            for(auto& [g,out]:pairs){
                int bg=background(g);
                for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x){
                    if((g[y][x]==bg)!=(out[y][x]==bg)){samePosRecolor=false;break;}
                    if(g[y][x]!=out[y][x]){
                        if(hitCol<0)hitCol=out[y][x];
                        else if(hitCol!=out[y][x])samePosRecolor=false;
                    }
                }
            }
            if(samePosRecolor&&hitCol>=0){
                for(int shapeMode:{0,1})for(int rotLim:{4,8,1}){
                    auto runPlug=[wCol,hitCol,shapeMode,rotLim](const Grid& g)->std::optional<Grid>{
                        int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                        Grid pocketGrid(h,Row(w,0));
                        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
                            if(g[y][x]!=bg)continue;
                            bool wl=false,wr=false,wu=false,wd=false;
                            for(int xx=0;xx<x;++xx)if(g[y][xx]==wCol){wl=true;break;}
                            for(int xx=x+1;xx<w;++xx)if(g[y][xx]==wCol){wr=true;break;}
                            for(int yy=0;yy<y;++yy)if(g[yy][x]==wCol){wu=true;break;}
                            for(int yy=y+1;yy<h;++yy)if(g[yy][x]==wCol){wd=true;break;}
                            if((wl&&wr)||(wu&&wd))pocketGrid[y][x]=1;
                        }
                        auto pockets=regions(pocketGrid,0,0);
                        pockets.erase(std::remove_if(pockets.begin(),pockets.end(),[&](const Region& p){
                            for(auto [x,y]:p.points){
                                if((x>0&&g[y][x-1]==wCol)||(x+1<w&&g[y][x+1]==wCol)||(y>0&&g[y-1][x]==wCol)||(y+1<h&&g[y+1][x]==wCol))return false;
                            }
                            return true;
                        }),pockets.end());
                        if(pockets.empty())return {};
                        Grid candGrid=g;
                        for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(candGrid[y][x]==wCol)candGrid[y][x]=bg;
                        auto shapes=regions(candGrid,bg,shapeMode);
                        if(shapes.empty())return {};
                        int wMinY=h,wMaxY=-1,wMinX=w,wMaxX=-1;
                        for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(g[y][x]==wCol){
                            wMinY=std::min(wMinY,y);wMaxY=std::max(wMaxY,y);
                            wMinX=std::min(wMinX,x);wMaxX=std::max(wMaxX,x);
                        }
                        Grid res=g;
                        bool any=false;
                        for(const auto& s:shapes){
                            int sw=s.r-s.l+1,sh=s.b-s.t+1;
                            int appDx=0,appDy=0;
                            if(s.t>wMaxY)appDy=1;
                            else if(s.b<wMinY)appDy=-1;
                            else if(s.l>wMaxX)appDx=1;
                            else if(s.r<wMinX)appDx=-1;
                            bool plugs=false;
                            for(int r=0;r<rotLim&&!plugs;++r){
                                std::vector<Point> rpts;
                                for(auto [x,y]:s.points){
                                    int lx=x-s.l,ly=y-s.t;
                                    int rx=lx,ry=ly;
                                    if(r==1){rx=sh-1-ly;ry=lx;}
                                    else if(r==2){rx=sw-1-lx;ry=sh-1-ly;}
                                    else if(r==3){rx=ly;ry=sw-1-lx;}
                                    else if(r==4){rx=sw-1-lx;ry=ly;}
                                    else if(r==5){rx=lx;ry=sh-1-ly;}
                                    else if(r==6){rx=ly;ry=lx;}
                                    else if(r==7){rx=sh-1-ly;ry=sw-1-lx;}
                                    rpts.push_back({rx,ry});
                                }
                                for(const auto& pk:pockets){
                                    if(pk.points.size()>rpts.size())continue;
                                    auto [p0x,p0y]=pk.points[0];
                                    for(auto [qx,qy]:rpts){
                                        int dx=p0x-qx,dy=p0y-qy;
                                        bool collide=false;
                                        std::set<Point> placed;
                                        for(auto [ux,uy]:rpts){
                                            int nx=ux+dx,ny=uy+dy;
                                            if(nx>=0&&ny>=0&&nx<w&&ny<h&&g[ny][nx]==wCol){collide=true;break;}
                                            if(appDx||appDy){
                                                for(int k=1;k<=std::max(h,w);++k){
                                                    int ax=nx+k*appDx,ay=ny+k*appDy;
                                                    if(ax<0||ay<0||ax>=w||ay>=h)break;
                                                    if(g[ay][ax]==wCol){collide=true;break;}
                                                }
                                                if(collide)break;
                                            }
                                            placed.insert({nx,ny});
                                        }
                                        if(collide)continue;
                                        bool covers=true;
                                        for(auto pt:pk.points)if(!placed.contains(pt)){covers=false;break;}
                                        if(covers){plugs=true;break;}
                                    }
                                    if(plugs)break;
                                }
                            }
                            if(plugs){
                                for(auto [x,y]:s.points){res[y][x]=hitCol;any=true;}
                            }
                        }
                        return any?std::optional<Grid>(res):std::nullopt;
                    };
                    if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runPlug(p.first)==p.second;})){
                        result.push_back({"rel cavity-plug(rot="+std::to_string(rotLim)+")",3.15,runPlug});
                        return;
                    }
                }
            }
        }
    }

    {
        for(int lCol=0;lCol<10;++lCol){
            if(lCol==bg0)continue;
            bool hasSingleLine=true;
            for(auto& [g,out]:pairs){
                int h=int(g.size()),w=int(g[0].size()),hr=0,vc=0;
                for(int y=0;y<h;++y)if(std::all_of(g[y].begin(),g[y].end(),[lCol](int v){return v==lCol;}))++hr;
                for(int x=0;x<w;++x){
                    bool all=true;
                    for(int y=0;y<h;++y)if(g[y][x]!=lCol)all=false;
                    if(all)++vc;
                }
                if(hr+vc!=1){hasSingleLine=false;break;}
            }
            if(!hasSingleLine)continue;
            int aCol=-1,actNewCol=-1;
            const auto& g0=pairs[0].first;
            const auto& o0=pairs[0].second;
            for(size_t y=0;y<g0.size()&&aCol<0;++y)for(size_t x=0;x<g0[y].size();++x){
                if(g0[y][x]!=bg0&&g0[y][x]!=lCol&&o0[y][x]!=g0[y][x]&&o0[y][x]!=bg0&&o0[y][x]!=lCol){
                    aCol=g0[y][x];
                    actNewCol=o0[y][x];
                    break;
                }
            }
            if(aCol<0)continue;
            auto runBeamPush=[lCol,aCol,actNewCol](const Grid& g)->std::optional<Grid>{
                int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                int hrIdx=-1,vcIdx=-1,hrCnt=0,vcCnt=0;
                for(int y=0;y<h;++y)if(std::all_of(g[y].begin(),g[y].end(),[lCol](int v){return v==lCol;})){hrIdx=y;++hrCnt;}
                for(int x=0;x<w;++x){
                    bool all=true;
                    for(int y=0;y<h;++y)if(g[y][x]!=lCol)all=false;
                    if(all){vcIdx=x;++vcCnt;}
                }
                if(hrCnt+vcCnt!=1)return {};
                bool isH=(hrCnt==1);
                int lineIdx=isH?hrIdx:vcIdx;
                Grid res=g;
                int span=isH?w:h,len=isH?h:w;
                auto at=[&](Grid& m,int s,int t)->int&{return isH?m[t][s]:m[s][t];};
                auto atC=[&](const Grid& m,int s,int t)->int{return isH?m[t][s]:m[s][t];};
                int actorSide=0;
                for(int s=0;s<span;++s)for(int t=0;t<len;++t)if(atC(g,s,t)==aCol){
                    if(t==lineIdx)return {};
                    int side=(t<lineIdx?-1:1);
                    if(actorSide&&actorSide!=side)return {};
                    actorSide=side;
                }
                if(!actorSide)return {};
                bool any=false;
                for(int s=0;s<span;++s){
                    bool hasA=false;
                    int firstA=lineIdx;
                    for(int t=0;t<len;++t){
                        if(atC(g,s,t)==aCol){
                            hasA=true;
                            at(res,s,t)=actNewCol;
                            if(actorSide<0)firstA=(firstA==lineIdx?t:std::min(firstA,t));
                            else firstA=(firstA==lineIdx?t:std::max(firstA,t));
                        }
                    }
                    if(!hasA)continue;
                    any=true;
                    int step=-actorSide;
                    for(int t=firstA+step;t>=0&&t<len&&t!=lineIdx;t+=step)if(atC(res,s,t)==bg)at(res,s,t)=aCol;
                    std::vector<int> pushed;
                    for(int t=lineIdx+step;t>=0&&t<len;t+=step){
                        int v=atC(g,s,t);
                        if(v!=bg&&v!=lCol&&v!=aCol)pushed.push_back(v);
                        at(res,s,t)=lCol;
                    }
                    int wallT=(step>0)?(len-1):0;
                    for(int i=int(pushed.size())-1;i>=0&&wallT>=0&&wallT<len;--i){
                        at(res,s,wallT)=pushed[i];
                        wallT-=step;
                    }
                }
                return any?std::optional<Grid>(res):std::nullopt;
            };
            if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runBeamPush(p.first)==p.second;})){
                result.push_back({"rel beam-cross-push",3.15,runBeamPush});
                return;
            }
        }
    }
}

void inContextLegends(const Pairs& pairs,Candidates& result){
    bool sameDims=true;
    for(auto& [g,out]:pairs)if(g.size()!=out.size()||g[0].size()!=out[0].size())sameDims=false;

    auto extractDominoMap=[](const Grid& sub,int bg,int connMode,int dirMode,std::array<int,10>& mp,std::vector<Point>& domPts)->bool{
        mp.fill(-1);
        domPts.clear();
        auto parts=regions(sub,bg,connMode);
        int nonDom=0,domCnt=0;
        for(auto& r:parts){
            if(r.points.size()==2){
                auto p0=r.points[0],p1=r.points[1];
                if(std::tie(p1.second,p1.first)<std::tie(p0.second,p0.first))std::swap(p0,p1);
                int c0=sub[p0.second][p0.first],c1=sub[p1.second][p1.first];
                if(c0!=c1){
                    ++domCnt;
                    domPts.push_back(p0);domPts.push_back(p1);
                    auto bind=[&](int a,int b){
                        if(mp[a]!=-1&&mp[a]!=b)return false;
                        mp[a]=b;
                        return true;
                    };
                    if(dirMode==0&&!bind(c0,c1))return false;
                    if(dirMode==1&&!bind(c1,c0))return false;
                    if(dirMode==2&&(!bind(c0,c1)||!bind(c1,c0)))return false;
                    continue;
                }
            }
            ++nonDom;
        }
        return domCnt>=1;
    };

    for(int isH:{1,0})for(int side:{0,1})for(bool cropMain:{true,false}){
        if(!cropMain&&!sameDims)continue;
        for(int connMode:{4,2})for(int dirMode:{0,1,2}){
            auto runPanel=[isH,side,cropMain,connMode,dirMode,extractDominoMap](const Grid& g)->std::optional<Grid>{
                int h=int(g.size()),w=int(g[0].size()),bg=background(g);
                int sepIdx=-1;
                if(isH){
                    for(int y=1;y<h-1;++y){
                        int c=g[y][0];
                        if(c!=bg&&std::all_of(g[y].begin(),g[y].end(),[c](int v){return v==c;})){
                            if(sepIdx>=0)return {};
                            sepIdx=y;
                        }
                    }
                }else{
                    for(int x=1;x<w-1;++x){
                        int c=g[0][x];
                        if(c==bg)continue;
                        bool all=true;
                        for(int y=0;y<h;++y)if(g[y][x]!=c)all=false;
                        if(all){
                            if(sepIdx>=0)return {};
                            sepIdx=x;
                        }
                    }
                }
                if(sepIdx<0)return {};
                auto slice=[&](int y0,int y1,int x0,int x1){
                    Grid s(y1-y0,Row(x1-x0));
                    for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x)s[y-y0][x-x0]=g[y][x];
                    return s;
                };
                int ay0=0,ay1=isH?sepIdx:h,ax0=0,ax1=isH?w:sepIdx;
                int by0=isH?sepIdx+1:0,by1=h,bx0=isH?0:sepIdx+1,bx1=w;
                Grid leg=(side==0)?slice(ay0,ay1,ax0,ax1):slice(by0,by1,bx0,bx1);
                int my0=(side==0)?by0:ay0,my1=(side==0)?by1:ay1,mx0=(side==0)?bx0:ax0,mx1=(side==0)?bx1:ax1;
                Grid mainG=slice(my0,my1,mx0,mx1);
                std::array<int,10> mp;
                std::vector<Point> domPts;
                if(!extractDominoMap(leg,bg,connMode,dirMode,mp,domPts))return {};
                bool changed=false;
                for(auto& row:mainG)for(int& v:row)if(v>=0&&v<10&&mp[v]!=-1&&mp[v]!=v){v=mp[v];changed=true;}
                if(!changed)return {};
                if(cropMain)return mainG;
                Grid res=g;
                for(int y=my0;y<my1;++y)for(int x=mx0;x<mx1;++x)res[y][x]=mainG[y-my0][x-mx0];
                return res;
            };
            if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runPanel(p.first)==p.second;})){
                result.push_back({"incontext legend-panel(crop="+std::to_string(cropMain)+",dir="+std::to_string(dirMode)+")",3.05,runPanel});
                break;
            }
        }
    }

    if(!sameDims)return;

    for(int connMode:{4,2})for(int dirMode:{0,1,2})for(bool eraseLeg:{false,true}){
        auto runDomMap=[connMode,dirMode,eraseLeg,extractDominoMap](const Grid& g)->std::optional<Grid>{
            int h=int(g.size()),w=int(g[0].size()),bg=background(g);
            std::array<int,10> mp;
            std::vector<Point> domPts;
            if(!extractDominoMap(g,bg,connMode,dirMode,mp,domPts))return {};
            Grid isDom(h,Row(w,0));
            for(auto [x,y]:domPts)isDom[y][x]=1;
            Grid res=g;
            bool changed=false;
            for(int y=0;y<h;++y)for(int x=0;x<w;++x){
                if(isDom[y][x]){
                    if(eraseLeg)res[y][x]=bg;
                    continue;
                }
                int v=g[y][x];
                if(v>=0&&v<10&&mp[v]!=-1&&mp[v]!=v){res[y][x]=mp[v];changed=true;}
            }
            return changed?std::optional<Grid>(res):std::nullopt;
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runDomMap(p.first)==p.second;})){
            result.push_back({"incontext domino-colormap(dir="+std::to_string(dirMode)+",erase="+std::to_string(eraseLeg)+")",3.0+0.1*eraseLeg,runDomMap});
            return;
        }
    }

    for(int connMode:{4,2})for(int vecSign:{1,-1})for(int actKind:{0,1,2})for(bool eraseLeg:{false,true}){
        auto runDomDir=[connMode,vecSign,actKind,eraseLeg](const Grid& g)->std::optional<Grid>{
            int h=int(g.size()),w=int(g[0].size()),bg=background(g);
            auto parts=regions(g,bg,connMode);
            Grid isDom(h,Row(w,0));
            std::vector<std::pair<Point,Point>> doms;
            std::array<bool,10> inCanvas{};
            int canvasCnt=0;
            for(auto& r:parts){
                if(r.points.size()==2&&g[r.points[0].second][r.points[0].first]!=g[r.points[1].second][r.points[1].first]){
                    doms.push_back({r.points[0],r.points[1]});
                    isDom[r.points[0].second][r.points[0].first]=1;
                    isDom[r.points[1].second][r.points[1].first]=1;
                }else{
                    ++canvasCnt;
                    for(auto [x,y]:r.points)inCanvas[g[y][x]]=true;
                }
            }
            if(doms.empty()||!canvasCnt)return {};
            std::array<bool,10> hasDir{};
            std::array<Point,10> dir{};
            for(auto [p0,p1]:doms){
                int c0=g[p0.second][p0.first],c1=g[p1.second][p1.first];
                if(inCanvas[c0]==inCanvas[c1])return {};
                Point pA=inCanvas[c0]?p0:p1,pT=inCanvas[c0]?p1:p0;
                int actor=g[pA.second][pA.first];
                Point d{vecSign*(pT.first-pA.first),vecSign*(pT.second-pA.second)};
                if(!d.first&&!d.second)return {};
                if(hasDir[actor]&&dir[actor]!=d)return {};
                hasDir[actor]=true;dir[actor]=d;
            }
            Grid canvas=g;
            for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(isDom[y][x])canvas[y][x]=bg;
            auto objs=regions(canvas,bg,connMode==4?0:1);
            Grid res(h,Row(w,bg));
            bool any=false;
            if(actKind==0){
                for(auto& o:objs)if(!hasDir[o.color])for(auto [x,y]:o.points)res[y][x]=o.color;
                for(auto& o:objs)if(hasDir[o.color]){
                    auto [dx,dy]=dir[o.color];
                    any=true;
                    for(auto [x,y]:o.points){
                        int nx=x+dx,ny=y+dy;
                        if(nx>=0&&ny>=0&&nx<w&&ny<h)res[ny][nx]=o.color;
                    }
                }
            }else if(actKind==1){
                for(auto& o:objs)if(!hasDir[o.color])for(auto [x,y]:o.points)res[y][x]=o.color;
                if(!eraseLeg)for(auto [p0,p1]:doms){res[p0.second][p0.first]=g[p0.second][p0.first];res[p1.second][p1.first]=g[p1.second][p1.first];}
                std::vector<int> mov;
                for(int i=0;i<int(objs.size());++i)if(hasDir[objs[i].color])mov.push_back(i);
                std::sort(mov.begin(),mov.end(),[&](int a,int b){
                    auto [dxa,dya]=dir[objs[a].color];
                    auto [dxb,dyb]=dir[objs[b].color];
                    return (objs[a].l*dxa+objs[a].t*dya)>(objs[b].l*dxb+objs[b].t*dyb);
                });
                for(int idx:mov){
                    auto& o=objs[idx];
                    auto [dx,dy]=dir[o.color];
                    int step=0;
                    while(step<30){
                        bool ok=true;
                        for(auto [x,y]:o.points){
                            int nx=x+(step+1)*dx,ny=y+(step+1)*dy;
                            if(nx<0||ny<0||nx>=w||ny>=h||res[ny][nx]!=bg){ok=false;break;}
                        }
                        if(!ok)break;
                        ++step;
                    }
                    if(step>0)any=true;
                    for(auto [x,y]:o.points)res[y+step*dy][x+step*dx]=o.color;
                }
            }else{
                res=canvas;
                if(!eraseLeg)for(auto [p0,p1]:doms){res[p0.second][p0.first]=g[p0.second][p0.first];res[p1.second][p1.first]=g[p1.second][p1.first];}
                for(auto& o:objs)if(hasDir[o.color]){
                    auto [dx,dy]=dir[o.color];
                    std::set<Point> selfPts(o.points.begin(),o.points.end());
                    for(auto [x,y]:o.points){
                        for(int k=1;k<=30;++k){
                            int nx=x+k*dx,ny=y+k*dy;
                            if(nx<0||ny<0||nx>=w||ny>=h)break;
                            if(selfPts.contains({nx,ny}))continue;
                            if(res[ny][nx]!=bg)break;
                            res[ny][nx]=o.color;
                            any=true;
                        }
                    }
                }
            }
            if(!eraseLeg&&actKind==0)for(auto [p0,p1]:doms){res[p0.second][p0.first]=g[p0.second][p0.first];res[p1.second][p1.first]=g[p1.second][p1.first];}
            return any?std::optional<Grid>(res):std::nullopt;
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runDomDir(p.first)==p.second;})){
            result.push_back({"incontext domino-dir(act="+std::to_string(actKind)+",sign="+std::to_string(vecSign)+",erase="+std::to_string(eraseLeg)+")",3.1+0.1*eraseLeg,runDomDir});
            return;
        }
    }

    auto d8Norm=[](const Grid& g,const Region& r,int rot){
        int sw=r.r-r.l+1,sh=r.b-r.t+1;
        std::vector<std::pair<Point,int>> pcs;
        pcs.reserve(r.points.size());
        for(auto [x,y]:r.points){
            int lx=x-r.l,ly=y-r.t,rx=lx,ry=ly;
            if(rot==1){rx=sh-1-ly;ry=lx;}
            else if(rot==2){rx=sw-1-lx;ry=sh-1-ly;}
            else if(rot==3){rx=ly;ry=sw-1-lx;}
            else if(rot==4){rx=sw-1-lx;ry=ly;}
            else if(rot==5){rx=lx;ry=sh-1-ly;}
            else if(rot==6){rx=ly;ry=lx;}
            else if(rot==7){rx=sh-1-ly;ry=sw-1-lx;}
            pcs.push_back({{ry,rx},g[y][x]});
        }
        std::sort(pcs.begin(),pcs.end());
        std::vector<Point> mask;
        Row cols;
        mask.reserve(pcs.size());cols.reserve(pcs.size());
        for(auto& [yx,c]:pcs){mask.push_back({yx.second,yx.first});cols.push_back(c);}
        return std::make_pair(std::move(mask),std::move(cols));
    };

    for(int connMode:{4,2})for(int rotLim:{1,8})for(bool keepBase:{false,true})for(bool eraseTwin:{false,true}){
        auto runMultiTwin=[connMode,rotLim,keepBase,eraseTwin,d8Norm](const Grid& g)->std::optional<Grid>{
            int bg=background(g);
            auto raw=regions(g,bg,connMode);
            std::vector<Region> shapes;
            for(auto& r:raw)if(r.points.size()>=3)shapes.push_back(std::move(r));
            if(shapes.size()<2||shapes.size()>35)return {};
            std::vector<int> nCols(shapes.size()),majCol(shapes.size());
            bool hasMulti=false,hasMono=false;
            for(size_t i=0;i<shapes.size();++i){
                std::array<int,10> cnt{};
                for(auto [x,y]:shapes[i].points)++cnt[g[y][x]];
                int nc=0,mc=0;
                for(int c=0;c<10;++c){if(cnt[c])++nc;if(cnt[c]>cnt[mc])mc=c;}
                nCols[i]=nc;majCol[i]=mc;
                if(nc>=2)hasMulti=true;
                if(nc==1)hasMono=true;
            }
            if(!hasMulti||!hasMono)return {};
            Grid res=g;
            std::vector<bool> usedTwin(shapes.size(),false);
            bool any=false;
            for(size_t i=0;i<shapes.size();++i){
                if(nCols[i]!=1)continue;
                auto [sMask,sCols]=d8Norm(g,shapes[i],0);
                Row bestCols;
                int matchedTwin=-1;
                for(size_t j=0;j<shapes.size();++j){
                    if(nCols[j]<2||shapes[j].points.size()!=shapes[i].points.size())continue;
                    for(int r=0;r<rotLim;++r){
                        auto [tMask,tCols]=d8Norm(g,shapes[j],r);
                        if(tMask!=sMask)continue;
                        if(keepBase)for(int& c:tCols)if(c==majCol[j])c=majCol[i];
                        if(!bestCols.empty()&&bestCols!=tCols)return {};
                        bestCols=std::move(tCols);
                        matchedTwin=int(j);
                    }
                }
                if(bestCols.empty())continue;
                usedTwin[matchedTwin]=true;
                auto pts=shapes[i].points;
                std::sort(pts.begin(),pts.end(),[](Point a,Point b){return std::tie(a.second,a.first)<std::tie(b.second,b.first);});
                for(size_t k=0;k<pts.size();++k){
                    if(res[pts[k].second][pts[k].first]!=bestCols[k])any=true;
                    res[pts[k].second][pts[k].first]=bestCols[k];
                }
            }
            if(eraseTwin)for(size_t j=0;j<shapes.size();++j)if(usedTwin[j])for(auto [x,y]:shapes[j].points)res[y][x]=bg;
            return any?std::optional<Grid>(res):std::nullopt;
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runMultiTwin(p.first)==p.second;})){
            result.push_back({"incontext shape-twin(multi,rot="+std::to_string(rotLim)+",base="+std::to_string(keepBase)+")",3.15+0.1*eraseTwin,runMultiTwin});
            return;
        }
    }

    std::vector<int> uModes{-1};
    for(int c=0;c<10;++c){
        bool inAll=true;
        for(auto& [g,out]:pairs){
            int bg=background(g);
            if(c==bg){inAll=false;break;}
            bool has=false;
            for(auto& row:g)for(int v:row)if(v==c)has=true;
            if(!has){inAll=false;break;}
        }
        if(inAll)uModes.push_back(c);
    }
    for(int connMode:{4,2})for(int rotLim:{1,8})for(int uMode:uModes)for(bool eraseTwin:{false,true}){
        auto runMonoTwin=[connMode,rotLim,uMode,eraseTwin,d8Norm](const Grid& g)->std::optional<Grid>{
            int bg=background(g);
            auto raw=regions(g,bg,connMode==4?0:1);
            std::vector<Region> shapes;
            std::array<int,10> shapeCnt{};
            for(auto& r:raw)if(r.points.size()>=3){++shapeCnt[r.color];shapes.push_back(std::move(r));}
            if(shapes.size()<2||shapes.size()>35)return {};
            int uCol=uMode;
            if(uMode==-1){
                int best=0,ties=0;
                for(int c=0;c<10;++c){
                    if(shapeCnt[c]>best){best=shapeCnt[c];uCol=c;ties=1;}
                    else if(shapeCnt[c]==best&&best>0)++ties;
                }
                if(best<2||ties>1)return {};
            }else if(!shapeCnt[uCol])return {};
            Grid res=g;
            std::vector<bool> usedTwin(shapes.size(),false);
            bool any=false;
            for(size_t i=0;i<shapes.size();++i){
                if(shapes[i].color!=uCol)continue;
                auto [sMask,sCols]=d8Norm(g,shapes[i],0);
                int targetCol=-1,matchedTwin=-1;
                for(size_t j=0;j<shapes.size();++j){
                    if(shapes[j].color==uCol||shapes[j].points.size()!=shapes[i].points.size())continue;
                    for(int r=0;r<rotLim;++r){
                        if(d8Norm(g,shapes[j],r).first==sMask){
                            if(targetCol!=-1&&targetCol!=shapes[j].color)return {};
                            targetCol=shapes[j].color;
                            matchedTwin=int(j);
                            break;
                        }
                    }
                }
                if(targetCol<0)continue;
                usedTwin[matchedTwin]=true;
                any=true;
                for(auto [x,y]:shapes[i].points)res[y][x]=targetCol;
            }
            if(eraseTwin)for(size_t j=0;j<shapes.size();++j)if(usedTwin[j])for(auto [x,y]:shapes[j].points)res[y][x]=bg;
            return any?std::optional<Grid>(res):std::nullopt;
        };
        if(std::all_of(pairs.begin(),pairs.end(),[&](auto& p){return runMonoTwin(p.first)==p.second;})){
            result.push_back({"incontext shape-twin(mono,rot="+std::to_string(rotLim)+",u="+std::to_string(uMode)+")",3.1+(uMode>=0?0.2:0.0)+0.1*eraseTwin,runMonoTwin});
            return;
        }
    }
}

Candidates learn(const Pairs& pairs,unsigned use){
    Candidates result;
    auto finish=[&]{
        std::stable_sort(result.begin(),result.end(),[](auto& a,auto& b){return a.cost<b.cost;});
        return result;
    };
    if(use&Hierarchy)hierarchy(pairs,result);
    if(use&PhysicsTile)tileDecode(pairs,result);
    if(use&InContext)inContextLegends(pairs,result);
    if(!(use&~Hierarchy))return finish();
    for(auto& [g,out]:pairs)
        if(g.size()!=out.size()||g[0].size()!=out[0].size()){
            if(use&Canvas){auto more=canvases(pairs);result.insert(result.end(),more.begin(),more.end());}
            return finish();
        }
    std::set<std::string> seen;
    if(use&TreeModel)trees(pairs,result);
    if(use&Flood)waves(pairs,result);
    if(use&MotionModel)motions(pairs,result);
    if(use&Pattern)patterns(pairs,result);
    if(use&Field)fields(pairs,result);
    if(use&Local)for(bool rotate:{false,true}){
        auto s=observe(pairs,rotate);
        for(int mode=0;mode<3;++mode){
            bool repeat=mode==2;
            auto p=repeat?grow(pairs,rotate):fit(s,mode,false);
            if(!p||!replay(*p,pairs,rotate,repeat))continue;
            auto name=describe(*p,s)+(rotate?" rotated":"")+(repeat?" repeat":"");
            if(!seen.insert(name).second)continue;
            double cost=3+rotate+repeat;
            for(auto& c:*p)cost+=1+c.tests.size();
            result.push_back({name,cost,[program=*p,rotate,repeat](const Grid& g){return iterate(program,g,rotate,repeat);}});
        }
    }
    if(use&OrbitPath)orbitAndPath(pairs,result);
    if(use&PhysicsTile)physicsAndTiles(pairs,result);
    if(use&RelationalQuant)relationalQuantifiers(pairs,result);
    return finish();
}

}
Candidates solve(const Pairs& pairs){
    if(pairs.size()<2)return {};
    for(auto& [g,out]:pairs)
        for(auto* grid:{&g,&out}){
            if(grid->empty()||grid->size()>30||grid->front().empty()||grid->front().size()>30)return {};
            for(auto& r:*grid)if(r.size()!=grid->front().size()||std::any_of(r.begin(),r.end(),[](int c){return c<0||c>9;}))return {};
        }
    unsigned mask=std::getenv("INFOCELL_LIFT_ONLY")?Hierarchy:(All&~TreeModel);
    auto candidates=learn(pairs,mask);
    unsigned use=0;
    for(auto& p:candidates)use|=family(p.text);
    for(size_t i=0;use&&i<pairs.size();++i){
        auto rest=pairs;
        rest.erase(rest.begin()+i);
        unsigned passed=0;
        auto fold=learn(rest,use);
        std::map<unsigned,double> minCost;
        for(auto& p:fold){
            auto f=family(p.text);
            if(passed&f)continue;
            if(!minCost.contains(f))minCost[f]=p.cost;
            if(p.cost>minCost[f]+1)continue;
            if(p.predict(pairs[i].first)==pairs[i].second)passed|=f;
        }
        use&=passed;
    }
    std::erase_if(candidates,[&](auto& p){return !(family(p.text)&use);});
    return candidates;
}

Candidates proposePartial(const Pairs& pairs,int limit){
    Candidates out;
    if(pairs.size()<2||limit<=0)return out;
    for(auto& [g,goal]:pairs){
        if(g.empty()||g.size()>30||g.front().empty()||g.front().size()>30)return out;
        if(g.size()!=goal.size()||g[0].size()!=goal[0].size())return out;
    }
    auto s=observe(pairs,false);
    Samples cur=s;
    std::set<std::string> seen;
    for(int step=0;step<limit&&int(out.size())<limit;++step){
        auto cl=fit(cur,0,true);
        if(!cl||cl->empty())break;
        Program one{cl->front()};
        int hits1=0;
        bool ok1=true;
        for(auto& [g,goal]:pairs){
            auto m=iterate(one,g,false,false);
            if(!m){ok1=false;break;}
            for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x){
                if((*m)[y][x]!=g[y][x]){
                    if((*m)[y][x]!=goal[y][x]){ok1=false;break;}
                    ++hits1;
                }
            }
            if(!ok1)break;
        }
        if(!ok1||hits1<2)break;
        std::string name1=describe(one,s);
        double baseCost=2.0+0.45*double(one[0].tests.size());
        int hitsRep=0;
        bool okRep=true;
        for(auto& [g,goal]:pairs){
            auto m=iterate(one,g,false,true);
            if(!m){okRep=false;break;}
            for(size_t y=0;y<g.size();++y)for(size_t x=0;x<g[y].size();++x){
                if((*m)[y][x]!=g[y][x]){
                    if((*m)[y][x]!=goal[y][x]){okRep=false;break;}
                    ++hitsRep;
                }
            }
            if(!okRep)break;
        }
        if(okRep&&hitsRep>hits1&&int(out.size())<limit&&seen.insert(name1+" repeat").second){
            out.push_back({name1+" repeat",baseCost+0.3,[one](const Grid& g){return iterate(one,g,false,true);}});
        }
        if(int(out.size())<limit&&seen.insert(name1).second){
            out.push_back({name1,baseCost,[one](const Grid& g){return iterate(one,g,false,false);}});
        }
        bool advanced=false;
        for(size_t i=0;i<cur.values.size();++i){
            int v=one[0].predict(cur.values[i]);
            if(v>=0&&v!=cur.values[i][0]&&v==cur.desired[i]){
                cur.values[i][0]=v;
                advanced=true;
            }
        }
        if(!advanced)break;
    }
    return out;
}
}
