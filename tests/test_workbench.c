#include "workbench.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
static unsigned checks;
static void add(wr_program *p,const char *line) { wr_error e={0}; CHECK(wr_program_add(p,line,&e)); }
static void run(const wr_program *p,uint8_t *bytes,size_t size) {
    wr_document d; wr_error e={0}; CHECK(wr_document_init(&d,bytes,size,(wr_guard){WR_UNSAFE,0},&e)); CHECK(wr_apply(&d,p,nullptr,&e));
}
int main(void) {
    wb_model m,copy; wb_init(&m); wb_init(&copy); wr_error e={0}; size_t n,a,b;
    CHECK(wb_location(&m,"100ms",44100,&n,&e) && n==4410);
    CHECK(wb_location(&m,"0.1s",44100,&n,&e) && n==4410);
    CHECK(wb_location(&m,"100smpl",44100,&n,&e) && n==100);
    CHECK(wb_location(&m,"25%",1024,&n,&e) && n==256);
    CHECK(wb_location(&m,"0xff",1024,&n,&e) && n==255);
    const char *bad[]={"nan","inf","-1","20hz","1.5b","1.1smpl","101%","99999","","1s junk"};
    for (size_t i=0;i<sizeof(bad)/sizeof(*bad);++i) CHECK(!wb_location(&m,bad[i],1000,&n,&e));
    m.codec=WR_S16LE; m.rate=1000;
    CHECK(wb_location(&m,"1ms",2000,&n,&e) && n==2);
    CHECK(wb_location(&m,"3smpl",2000,&n,&e) && n==6);
    CHECK(wb_select(&m,"10ms:20ms",2000,&e));
    CHECK(wb_resolve(m.selection,2000,&a,&b,&e) && a==20 && b==40);
    wb_region original=m.selection;
    CHECK(!wb_select(&m,"80%:20%",2000,&e));
    CHECK(m.selection.from.value==original.from.value && m.selection.to.value==original.to.value);
    CHECK(wb_select(&m,"25%:75%",2000,&e)); CHECK(m.selection.from.unit==WR_PERCENT && m.selection.to.unit==WR_PERCENT);
    CHECK(wb_resolve(m.selection,4000,&a,&b,&e) && a==1000 && b==3000);
    CHECK(!wb_resolve((wb_region){{NAN,WR_BYTES},{100,WR_PERCENT},true},4000,&a,&b,&e));

    wr_program p={0},exported={0};
    add(&p,"codec alaw"); add(&p,"seed 42"); add(&p,"buffer 1 10%:40%"); add(&p,"use 1"); add(&p,"noise amount=0.1");
    add(&p,"off reverse"); add(&p,"range 70%:100%"); add(&p,"bitrot probability=0.1"); add(&p,"codec s16le");
    CHECK(wb_import(&m,&p,&e)); CHECK(m.count==3 && m.buffers[1].set && m.codec==WR_S16LE);
    CHECK(wb_export(&m,&exported,&e));
    uint8_t x[1024],y[1024]; for (size_t i=0;i<1024;++i) x[i]=y[i]=(uint8_t)i;
    run(&p,x,1024); run(&exported,y,1024); CHECK(!memcmp(x,y,1024));
    CHECK(wb_import(&copy,&exported,&e)); CHECK(copy.count==m.count && copy.buffers[1].from.unit==WR_PERCENT);
    CHECK(copy.seed==m.seed && copy.rate==m.rate && copy.codec==m.codec);

    wb_free(&m); wr_program_free(&p); wr_program_free(&exported);
    CHECK(wb_add_effect(&m,"xor mask=255",wb_bytes(0,4),&e));
    CHECK(wb_add_effect(&m,"reverse",wb_bytes(4,8),&e));
    CHECK(wb_export(&m,&p,&e));
    wb_action action=m.actions[0]; m.actions[0]=m.actions[1]; m.actions[1]=action;
    CHECK(wb_export(&m,&exported,&e));
    for (size_t i=0;i<8;++i) x[i]=y[i]=(uint8_t)i;
    run(&p,x,8); run(&exported,y,8); CHECK(!memcmp(x,y,8)); CHECK(x[0]==255 && x[4]==7 && x[7]==4);
    CHECK(!wb_add_effect(&m,"codec ulaw",m.selection,&e)); CHECK(m.count==2);
    CHECK(wb_clone(&copy,&m,&e)); CHECK(copy.actions!=m.actions);
    wb_free(&m); wb_free(&copy); wr_program_free(&p); wr_program_free(&exported);

    /* Repetition retains the action's scope and random stream, even after the
       next-edit settings change or a bypassed action is added at the end. */
    CHECK(!wb_repeat_effect(&m,&e) && m.count==0);
    m.codec=WR_S16LE; m.rate=8000; m.seed=42;
    CHECK(wb_select(&m,"25%:75%",1024,&e));
    CHECK(wb_add_effect(&m,"noise amount=0.125",m.selection,&e));
    CHECK(wb_add_effect(&m,"off reverse",wb_bytes(0,8),&e));
    m.codec=WR_ALAW; m.rate=22050; m.seed=777; m.selection=wb_bytes(10,20);
    CHECK(wb_repeat_effect(&m,&e) && m.count==3);
    CHECK(m.actions[2].effect.enabled && m.actions[2].effect.effect==m.actions[0].effect.effect);
    CHECK(m.actions[2].effect.params[0]==0.125);
    CHECK(m.actions[2].region.from.unit==WR_PERCENT && m.actions[2].region.to.unit==WR_PERCENT);
    CHECK(m.actions[2].region.from.value==25 && m.actions[2].region.to.value==75);
    CHECK(m.actions[2].codec==WR_S16LE && m.actions[2].rate==8000 && m.actions[2].seed==42);
    CHECK(m.codec==WR_ALAW && m.rate==22050 && m.seed==777);
    CHECK(m.selection.from.unit==WR_BYTES && m.selection.from.value==10 && m.selection.to.value==20);
    CHECK(wb_export(&m,&exported,&e)); CHECK(wb_import(&copy,&exported,&e));
    CHECK(copy.count==3 && copy.actions[2].seed==42 && copy.seed==777);
    add(&p,"codec s16le"); add(&p,"rate 8000"); add(&p,"range 25%:75%");
    add(&p,"seed 42"); add(&p,"noise amount=0.125"); add(&p,"seed 42"); add(&p,"noise amount=0.125");
    for (size_t i=0;i<1024;++i) x[i]=y[i]=(uint8_t)i;
    run(&p,x,1024); run(&exported,y,1024); CHECK(!memcmp(x,y,1024));
    for (size_t i=0;i<m.count;++i) m.actions[i].effect.enabled=false;
    CHECK(!wb_repeat_effect(&m,&e) && m.count==3);
    wb_free(&m); wb_free(&copy); wr_program_free(&p); wr_program_free(&exported);

    add(&p,"codec s16le"); add(&p,"rate 1000"); add(&p,"buffer 1 10ms:20smpl");
    add(&p,"use 1"); add(&p,"noise amount=0.1"); add(&p,"codec alaw"); add(&p,"rate 44100");
    add(&p,"range 0.1s:200ms"); add(&p,"repeat 3"); add(&p,"off repeat 2");
    CHECK(wb_import(&m,&p,&e) && m.count==4);
    CHECK(m.selection.from.value==4410 && m.selection.to.value==8820);
    CHECK(m.actions[3].region.from.value==20 && m.actions[3].region.to.value==40);
    CHECK(m.actions[3].codec==WR_S16LE && m.actions[3].seed==m.actions[0].seed);
    CHECK(wb_export(&m,&exported,&e));
    for (size_t i=0;i<1024;++i) x[i]=y[i]=(uint8_t)i;
    run(&p,x,1024); run(&exported,y,1024); CHECK(!memcmp(x,y,1024));
    wb_free(&m); wr_program_free(&p); wr_program_free(&exported);

    /* Stored regions are library instructions as well as UI state. */
    add(&p,"buffer 9 2:6"); add(&p,"use 9"); add(&p,"reverse");
    for (size_t i=0;i<8;++i) x[i]=(uint8_t)i;
    run(&p,x,8); CHECK(!memcmp(x,(uint8_t[]){0,1,5,4,3,2,6,7},8));
    wr_program_free(&p);
    const char *bad_buffers[]={"buffer 0 all","buffer 10 all","buffer 1","buffer 1 20%:10%","use 0","use 2 junk"};
    for (size_t i=0;i<sizeof(bad_buffers)/sizeof(*bad_buffers);++i) CHECK(!wr_program_add(&p,bad_buffers[i],&e));
    add(&p,"use 2"); add(&p,"reverse"); wr_document d;
    CHECK(wr_document_init(&d,x,8,(wr_guard){WR_UNSAFE,0},&e)); memcpy(y,x,8);
    CHECK(!wr_apply(&d,&p,nullptr,&e)); CHECK(!memcmp(x,y,8));
    CHECK(!wb_import(&m,&p,&e)); wr_program_free(&p);

    /* Every registry effect and codec must survive TUI import/export, including
       captured repeats after changing the next-edit range and settings. */
    for (wr_codec codec=WR_ULAW;codec<=WR_S16BE;++codec) {
        for (size_t effect=0;effect<wr_effect_count();++effect) {
            char line[WR_LINE_SIZE];
            snprintf(line,sizeof(line),"codec %s",wr_codec_name(codec)); add(&p,line);
            add(&p,"rate 44100"); add(&p,"seed 54321"); add(&p,"buffer 1 2smpl:500smpl");
            add(&p,"use 1"); add(&p,wr_effect_at(effect)->name);
            add(&p,"codec alaw"); add(&p,"rate 22050"); add(&p,"range 25%:75%"); add(&p,"seed 123");
            add(&p,"off reverse"); add(&p,"repeat 2"); add(&p,"noise amount=0.01");
            CHECK(wb_import(&m,&p,&e)); CHECK(wb_export(&m,&exported,&e));
            for (size_t i=0;i<sizeof(x);++i) x[i]=y[i]=(uint8_t)(i*37);
            run(&p,x,sizeof(x)); run(&exported,y,sizeof(y)); CHECK(!memcmp(x,y,sizeof(x)));
            wb_free(&m); wr_program_free(&p); wr_program_free(&exported);
        }
    }
    printf("workbench: %u checks passed\n",checks); return 0;
}
