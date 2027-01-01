// SPDX-License-Identifier: MIT
#include "geometry.h"
#include <assert.h>
#include <stdio.h>
#include <math.h>

static unsigned scenarios;
static int contained(Rect v,Rect f) {
    return f.size.width>0 && f.size.height>0 &&
           f.origin.x>=v.origin.x && f.origin.y>=v.origin.y &&
           f.origin.x+f.size.width<=v.origin.x+v.size.width &&
           f.origin.y+f.size.height<=v.origin.y+v.size.height;
}
static void valid(Rect v,int small) {
    Rect f={0};
    assert(keyboardPanelFrame(v,small,&f));
    assert(contained(v,f));
    assert(f.size.width>=480 && f.size.height>=198);
    assert(f.origin.x>=v.origin.x+4 && f.origin.y>=v.origin.y+6);
    assert(f.origin.x+f.size.width<=v.origin.x+v.size.width-4);
    assert(f.origin.y+f.size.height<=v.origin.y+v.size.height-6);
    assert(f.size.height==floor(f.size.width*.288)+60);
    ++scenarios;
}
static void invalid(Rect v,int small) {
    Rect f=rect(9,8,7,6);
    assert(!keyboardPanelFrame(v,small,&f));
    assert(f.origin.x==9 && f.origin.y==8 && f.size.width==7 && f.size.height==6);
    ++scenarios;
}
int main(void) {
    const double widths[]={488,489,640,800,1520,1920,2560,3840};
    const double heights[]={210,211,220,240,300,400,952,1200};
    for(unsigned i=0;i<sizeof(widths)/sizeof(*widths);++i)
        for(unsigned j=0;j<sizeof(heights)/sizeof(*heights);++j)
            for(int small=0;small<=1;++small)valid(rect(-3840,19,widths[i],heights[j]),small);
    for(int small=0;small<=1;++small) {
        invalid(rect(0,0,487,952),small);
        invalid(rect(0,0,1920,209),small);
        invalid(rect(0,0,1920,0),small);
        invalid(rect(0,0,-1,500),small);
        invalid(rect(0,NAN,1920,952),small);
        invalid(rect(INFINITY,0,1920,952),small);
        invalid(rect(0,0,1920,INFINITY),small);
    }
    // Keep the standard landscape geometry exactly unchanged.
    Rect f={0};
    assert(keyboardPanelFrame(rect(0,0,1520,952),0,&f));
    assert(f.origin.x==130 && f.origin.y==6 && f.size.width==1260 && f.size.height==422);
    ++scenarios;
    assert(keyboardPanelFrame(rect(0,0,1520,952),1,&f));
    assert(f.origin.x==335 && f.origin.y==6 && f.size.width==850 && f.size.height==304);
    ++scenarios;
    const Rect v=rect(-1000,-300,900,300);
    Rect b;
    assert(keyboardPanelFrame(v,0,&b));
    const double positions[]={-2000,-1000,-900,-300,-1,1,2000};
    for(unsigned i=0;i<sizeof(positions)/sizeof(*positions);++i)
        for(unsigned j=0;j<sizeof(positions)/sizeof(*positions);++j) {
            Point p;
            assert(keyboardDragOrigin(v,b,(Point){positions[i],positions[j]},&p));
            assert(contained(v,rect(p.x,p.y,b.size.width,b.size.height)));
            if(positions[i]<v.origin.x)assert(p.x==v.origin.x);
            if(positions[j]<v.origin.y)assert(p.y==v.origin.y);
            if(positions[i]>v.origin.x+v.size.width-b.size.width)assert(p.x==v.origin.x+v.size.width-b.size.width);
            if(positions[j]>v.origin.y+v.size.height-b.size.height)assert(p.y==v.origin.y+v.size.height-b.size.height);
            ++scenarios;
        }
    Point out={44,55};
    assert(!keyboardDragOrigin(rect(0,0,320,200),b,(Point){0,0},&out));
    assert(out.x==44 && out.y==55); ++scenarios;
    assert(!keyboardDragOrigin(v,b,(Point){NAN,1},&out)); ++scenarios;
    assert(!keyboardDragOrigin(v,rect(0,0,1000,600),(Point){2,3},&out)); ++scenarios;
    printf("PASS: %u geometry scenarios (real layout and drag function, no AppKit runtime)\n",scenarios);
}
