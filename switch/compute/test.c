/* M2c20: original lifted SIMD recurrence, serial/parallel comparison.
 * No retail code. Separate local stores and disjoint guest DMA ranges. */
#include "runtime/spu/spu_lifted_job.h"
#include "nx_vm.h"
#include "nx_dma_range.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <inttypes.h>

enum { BASE=0x0030b000, STRIDE=0x200, N=30000, UNROLL=8, ROUNDS=4 };
extern void spu_func_00001400(spu_context*);
#ifdef NX_COMPUTE_SCALE_DIAGNOSTIC
static unsigned char local[3][SPU_LS_SIZE] __attribute__((aligned(16)));
#else
static unsigned char local[2][SPU_LS_SIZE] __attribute__((aligned(16)));
#endif
struct job { unsigned id; uint32_t ea; uint64_t start,end; int rc; };
static unsigned arrived,release_workers;
static uint64_t now(void){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))abort();
    return (uint64_t)t.tv_sec*1000000000ull+(uint64_t)t.tv_nsec;
}
static void wait_for(unsigned* p,unsigned n){
    struct timespec d={0,1000000};
    uint64_t deadline=now()+5000000000ull;
    while(__atomic_load_n(p,__ATOMIC_ACQUIRE)<n){
        if(now()>=deadline){puts("COMPUTE_GATE_TIMEOUT");fflush(stdout);abort();}
        nanosleep(&d,NULL);
    }
}
static void* run(void* arg){
    struct job* j=arg;
    __atomic_add_fetch(&arrived,1,__ATOMIC_ACQ_REL);
    wait_for(&release_workers,1);
    j->start=now();
    j->rc=spu_run_lifted_job(spu_func_00001400,local[j->id],j->ea);
    j->end=now();
    return NULL;
}
static uint32_t seed(unsigned round,unsigned id,unsigned i){
    return 0x9e3779b9u*(i+1u) ^ (0x12345678u+round*0x10203u+id*0x2468aceu);
}
static void put(unsigned char* p,uint32_t v){
    p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;
}
static void reference(uint32_t v[16]){
    for(unsigned k=0;k<N*UNROLL;++k)
        for(unsigned i=0;i<4;++i){
            v[i]+=v[4+i];v[4+i]^=v[i];
            v[8+i]+=v[12+i];v[12+i]^=v[8+i];
        }
}
static int prepare(struct job* j,unsigned round){
    unsigned char mem[STRIDE];
    memset(mem,0xa5,sizeof mem);
    for(unsigned i=0;i<16;++i)put(mem+16+4*i,seed(round,j->id,i));
    memset(local[j->id],0,sizeof local[j->id]);
    memset(local[j->id]+0x300,0x5a,16);
    return nx_vm_copy_to_guest(j->ea-16,mem,sizeof mem);
}
static int verify(struct job* j,unsigned round){
    unsigned char mem[STRIDE],expect[STRIDE];uint32_t v[16];
    memset(expect,0xa5,sizeof expect);
    for(unsigned i=0;i<16;++i){v[i]=seed(round,j->id,i);put(expect+16+4*i,v[i]);}
    reference(v);
    for(unsigned i=0;i<16;++i)put(expect+16+128+4*i,v[i]);
    if(!nx_vm_copy_from_guest(mem,j->ea-16,sizeof mem)||memcmp(mem,expect,sizeof mem))return 0;
    for(unsigned i=0;i<16;i+=4)
        if(local[j->id][0x300+i]||local[j->id][0x301+i]||
           local[j->id][0x302+i]!=0x12||local[j->id][0x303+i]!=0x34)return 0;
    return j->rc==0&&j->end>j->start;
}
static void launch(struct job jobs[2],int parallel){
    pthread_attr_t attr;pthread_t threads[2];
    if(pthread_attr_init(&attr)||pthread_attr_setstacksize(&attr,2*1024*1024))abort();
    if(parallel){
        __atomic_store_n(&arrived,0,__ATOMIC_RELEASE);
        __atomic_store_n(&release_workers,0,__ATOMIC_RELEASE);
        for(unsigned i=0;i<2;++i)if(pthread_create(&threads[i],&attr,run,&jobs[i]))abort();
        wait_for(&arrived,2);
        __atomic_store_n(&release_workers,1,__ATOMIC_RELEASE);
        for(unsigned i=0;i<2;++i)if(pthread_join(threads[i],NULL))abort();
    }else{
        for(unsigned i=0;i<2;++i){
            __atomic_store_n(&arrived,0,__ATOMIC_RELEASE);
            __atomic_store_n(&release_workers,1,__ATOMIC_RELEASE);
            if(pthread_create(&threads[i],&attr,run,&jobs[i])||pthread_join(threads[i],NULL))abort();
        }
    }
    pthread_attr_destroy(&attr);
}
int nx_compute_test(void){
    int mapped=nx_dma_range_rw(BASE,2*STRIDE);
    printf("COMPUTE_MAPPED=%s\n",mapped?"PASS":"FAIL");
    if(!mapped)return 0;
    unsigned rounds=0,overlaps=0;
    uint64_t serial_ns=0,parallel_ns=0;
    for(unsigned r=0;r<ROUNDS;++r){
        struct job j[2]={{.id=0,.ea=BASE+16},{.id=1,.ea=BASE+STRIDE+16}};
        uint64_t seq=0,par=0,overlap=0;
        // Alternate order to reduce warm-cache bias. Host reference and
        // thread creation are outside the reported execution intervals.
        for(unsigned step=0;step<2;++step){
            int parallel=(r+step)&1;
            for(unsigned i=0;i<2;++i)if(!prepare(&j[i],r))return 0;
            launch(j,parallel);
            int ok=verify(&j[0],r)&&verify(&j[1],r);
            printf("COMPUTE_PAIR round=%u mode=%s worker0_ns=%" PRIu64 " worker1_ns=%" PRIu64 " %s\n",
                r,parallel?"parallel":"serial",j[0].end-j[0].start,j[1].end-j[1].start,ok?"PASS":"FAIL");
            if(!ok)return 0;
            if(parallel){
                uint64_t first=j[0].start<j[1].start?j[0].start:j[1].start;
                uint64_t last=j[0].end>j[1].end?j[0].end:j[1].end;
                uint64_t later=j[0].start>j[1].start?j[0].start:j[1].start;
                uint64_t earlier=j[0].end<j[1].end?j[0].end:j[1].end;
                par=last-first;overlap=earlier>later?earlier-later:0;
            }else seq=(j[0].end-j[0].start)+(j[1].end-j[1].start);
        }
        serial_ns+=seq;parallel_ns+=par;overlaps+=overlap>0;
        printf("COMPUTE_ROUND=%u serial_ns=%" PRIu64 " parallel_ns=%" PRIu64
            " overlap_ns=%" PRIu64 " PASS\n",r,seq,par,overlap);
        ++rounds;
    }
    printf("COMPUTE_ROUNDS=%u/4 LEAVES=%u VECTOR_OPS=%" PRIu64 " DMA_BYTES=%u\n",
        rounds,rounds*4,(uint64_t)rounds*4*N*UNROLL*4,rounds*4*128);
    printf("COMPUTE_PROFILE serial_ns=%" PRIu64 " parallel_ns=%" PRIu64 " overlap_rounds=%u/4\n",
        serial_ns,parallel_ns,overlaps);
    return rounds==ROUNDS;
}

#ifdef NX_COMPUTE_SCALE_DIAGNOSTIC
/* Keep the M2c20 leaf and reference unchanged. Compare equal work (three
 * jobs) using waves of 1, 2+1, or 3. Report the execution envelope of each
 * wave, excluding thread creation, joins and reference checking. */
static uint64_t scale_wave(struct job* jobs,unsigned n,unsigned round,
                           unsigned mode,unsigned wave,int* ok){
    pthread_attr_t attr;pthread_t threads[3];
    if(!n||n>3||pthread_attr_init(&attr)||
       pthread_attr_setstacksize(&attr,2*1024*1024))abort();
    __atomic_store_n(&arrived,0,__ATOMIC_RELEASE);
    __atomic_store_n(&release_workers,0,__ATOMIC_RELEASE);
    for(unsigned i=0;i<n;++i)
        if(pthread_create(&threads[i],&attr,run,&jobs[i]))abort();
    wait_for(&arrived,n);
    __atomic_store_n(&release_workers,1,__ATOMIC_RELEASE);
    for(unsigned i=0;i<n;++i)if(pthread_join(threads[i],NULL))abort();
    pthread_attr_destroy(&attr);
    uint64_t first=jobs[0].start,last=jobs[0].end;
    uint64_t latest=jobs[0].start,earliest=jobs[0].end;
    for(unsigned i=0;i<n;++i){
        struct job* j=&jobs[i];
        if(j->start<first)first=j->start;
        if(j->end>last)last=j->end;
        if(j->start>latest)latest=j->start;
        if(j->end<earliest)earliest=j->end;
    }
    for(unsigned i=0;i<n;++i){
        struct job* j=&jobs[i];
        int pass=verify(j,round);
        *ok &= pass;
        printf("SCALE_JOB round=%u mode=%u wave=%u id=%u start_ns=%" PRIu64
            " end_ns=%" PRIu64 " %s\n",round,mode,wave,j->id,
            j->start-first,j->end-first,pass?"PASS":"FAIL");
    }
    uint64_t envelope=last-first,common=earliest>latest?earliest-latest:0;
    printf("SCALE_WAVE round=%u mode=%u wave=%u jobs=%u envelope_ns=%" PRIu64
        " common_ns=%" PRIu64 " %s\n",round,mode,wave,n,envelope,common,*ok?"PASS":"FAIL");
    return envelope;
}
int nx_compute_scale_test(void){
    int mapped=nx_dma_range_rw(BASE,3*STRIDE);
    printf("SCALE_MAPPED=%s\n",mapped?"PASS":"FAIL");
    if(!mapped)return 0;
    uint64_t totals[3]={0,0,0};
    for(unsigned r=0;r<ROUNDS;++r){
        uint64_t times[3]={0,0,0};
        for(unsigned step=0;step<3;++step){
            unsigned mode=1+(r+step)%3;
            struct job j[3]={{.id=0,.ea=BASE+16},
                {.id=1,.ea=BASE+STRIDE+16},{.id=2,.ea=BASE+2*STRIDE+16}};
            for(unsigned i=0;i<3;++i)if(!prepare(&j[i],r+16))return 0;
            int ok=1;
            unsigned wave=0;
            for(unsigned offset=0;offset<3;offset+=mode){
                unsigned n=3-offset<mode?3-offset:mode;
                times[mode-1]+=scale_wave(j+offset,n,r+16,mode,wave++,&ok);
                if(!ok)return 0;
            }
            totals[mode-1]+=times[mode-1];
        }
        printf("SCALE_ROUND=%u one_ns=%" PRIu64 " two_ns=%" PRIu64
            " three_ns=%" PRIu64 " PASS\n",r+16,times[0],times[1],times[2]);
    }
    printf("SCALE_ROUNDS=4/4 LEAVES=36 VECTOR_OPS=34560000 DMA_BYTES=4608\n");
    printf("SCALE_PROFILE one_ns=%" PRIu64 " two_ns=%" PRIu64
        " three_ns=%" PRIu64 "\n",totals[0],totals[1],totals[2]);
    return 1;
}
#endif

#ifdef NX_COMPUTE_MIXED_DIAGNOSTIC
/* Main-thread PPU work competing with two or three SPU workers.
 * Modes: PPU only; 2 SPUs only; 3 SPUs only; PPU+2; PPU+3.
 * Same seed per round, same leaf/count, rotate mode order. */
enum { PPC_ITER=4000000, MIX_ROUNDS=4 };
extern int nx_ppu_compute(uint64_t*,uint32_t);
static void ppu_seed(uint64_t v[4],unsigned round){
    for(unsigned i=0;i<4;++i)
        v[i]=UINT64_C(0x9e3779b97f4a7c15)*(i+1)^
             (UINT64_C(0x123456789abcdef0)+round*UINT64_C(0x102030405));
}
static void ppu_reference(uint64_t v[4]){
    for(unsigned i=0;i<PPC_ITER;++i){
        v[0]+=v[1];v[1]^=v[0];v[2]+=v[3];v[3]^=v[2];
    }
}
static int mixed_round(unsigned r,unsigned mode){
    unsigned n=mode==0?0:(mode==1||mode==3?2:3);
    int ppu=mode==0||mode>=3;
    struct job j[3]={{.id=0,.ea=BASE+16},{.id=1,.ea=BASE+STRIDE+16},
                     {.id=2,.ea=BASE+2*STRIDE+16}};
    uint64_t v[4],expected[4];
    ppu_seed(v,r);memcpy(expected,v,sizeof v);
    for(unsigned i=0;i<n;++i)if(!prepare(&j[i],r))return 0;
    pthread_attr_t attr;pthread_t threads[3];
    if(pthread_attr_init(&attr)||pthread_attr_setstacksize(&attr,2*1024*1024))abort();
    __atomic_store_n(&arrived,0,__ATOMIC_RELEASE);
    __atomic_store_n(&release_workers,0,__ATOMIC_RELEASE);
    for(unsigned i=0;i<n;++i)if(pthread_create(&threads[i],&attr,run,&j[i]))abort();
    wait_for(&arrived,n);
    uint64_t begin=now(),ps=0,pe=0;
    __atomic_store_n(&release_workers,1,__ATOMIC_RELEASE);
    int ok=1;
    if(ppu){
        ps=now();
        ok=nx_ppu_compute(v,PPC_ITER);
        pe=now();
    }
    for(unsigned i=0;i<n;++i)if(pthread_join(threads[i],NULL))abort();
    pthread_attr_destroy(&attr);
    uint64_t last=ppu?pe:begin;
    if(ppu){
        ppu_reference(expected);
        ok &= !memcmp(v,expected,sizeof v)&&pe>ps;
        printf("MIX_PPU round=%u mode=%u start_ns=%" PRIu64 " end_ns=%" PRIu64 " %s\n",
            r,mode,ps-begin,pe-begin,ok?"PASS":"FAIL");
    }
    for(unsigned i=0;i<n;++i){
        int pass=verify(&j[i],r);
        ok &= pass;
        if(j[i].end>last)last=j[i].end;
        printf("MIX_SPU round=%u mode=%u id=%u start_ns=%" PRIu64 " end_ns=%" PRIu64 " %s\n",
            r,mode,i,j[i].start-begin,j[i].end-begin,pass?"PASS":"FAIL");
    }
    printf("MIX_MODE round=%u mode=%u spu=%u ppu=%u elapsed_ns=%" PRIu64
        " ppu_ns=%" PRIu64 " %s\n",r,mode,n,ppu,last-begin,pe-ps,ok?"PASS":"FAIL");
    return ok;
}
int nx_compute_mixed_test(void){
    int mapped=nx_dma_range_rw(BASE,3*STRIDE);
    printf("MIX_MAPPED=%s\n",mapped?"PASS":"FAIL");
    if(!mapped)return 0;
    for(unsigned r=0;r<MIX_ROUNDS;++r){
        for(unsigned step=0;step<5;++step)
            if(!mixed_round(32+r,(r+step)%5))return 0;
        printf("MIX_ROUND=%u PASS\n",32+r);
    }
    puts("MIX_ROUNDS=4/4 SPU_LEAVES=40 PPU_LEAVES=12 SPU_VECTOR_OPS=38400000 PPU_SCALAR_OPS=192000000");
    return 1;
}
#endif
