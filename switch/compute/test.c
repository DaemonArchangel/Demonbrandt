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
static void ppu_reference(uint64_t v[4],uint32_t iterations){
    for(unsigned i=0;i<iterations;++i){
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
        ppu_reference(expected,PPC_ITER);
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

#ifdef NX_BULK_DIAGNOSTIC
/* M2c23: original synthetic boundary and persistent worker fixtures.
 * Test-only worker policy. No changes to the production scheduler. */
int nx_ppu_bounds_test(void){
    static const uint32_t counts[]={0,1,2,3,31,32,255,256,4096,PPC_ITER,PPC_ITER+1,UINT32_MAX};
    for(unsigned i=0;i<sizeof counts/sizeof counts[0];++i){
        uint64_t guarded[6],want[6];
        guarded[0]=UINT64_C(0xd34db33f01234567);
        guarded[5]=UINT64_C(0x89abcdef76543210);
        ppu_seed(guarded+1,64+i);
        memcpy(want,guarded,sizeof want);
        uint32_t count=counts[i];
        int valid=count>0&&count<=PPC_ITER;
        if(valid)ppu_reference(want+1,count);
        int rc=nx_ppu_compute(guarded+1,count);
        int ok=rc==valid&&!memcmp(guarded,want,sizeof want);
        printf("BULK_PPU_CASE id=%u iterations=%" PRIu32 " accepted=%d %s\n",
            i,count,rc,ok?"PASS":"FAIL");
        if(!ok)return 0;
    }
    puts("BULK_PPU_CASES=12/12 ACCEPTED=9 REJECTED=3");
    return 1;
}

enum { BULK_WAVES=18 };
struct bulk_pool {
    pthread_mutex_t lock;
    pthread_cond_t cv;
    struct job j[3];
    unsigned epoch,mask,stop,ready,done,uses[3];
};
struct bulk_arg { struct bulk_pool* p; unsigned id; };
static void bulk_lock(struct bulk_pool* p){if(pthread_mutex_lock(&p->lock))abort();}
static void bulk_unlock(struct bulk_pool* p){if(pthread_mutex_unlock(&p->lock))abort();}
static void* bulk_worker(void* arg){
    struct bulk_arg* a=arg;
    struct bulk_pool* p=a->p;
    unsigned id=a->id,seen=0;
    bulk_lock(p);
    __atomic_add_fetch(&p->ready,1,__ATOMIC_ACQ_REL);
    for(;;){
        while(!p->stop&&seen==p->epoch)
            if(pthread_cond_wait(&p->cv,&p->lock))abort();
        if(p->stop){bulk_unlock(p);return NULL;}
        seen=p->epoch;
        int active=(p->mask>>id)&1;
        bulk_unlock(p);
        if(active){
            struct job* j=&p->j[id];
            ++p->uses[id];
            j->start=now();
            j->rc=spu_run_lifted_job(spu_func_00001400,local[id],j->ea);
            j->end=now();
        }
        // All three threads acknowledge each epoch, including dormant workers.
        // Release chain + main acquire makes job contents safe to read/reuse.
        __atomic_add_fetch(&p->done,1,__ATOMIC_ACQ_REL);
        bulk_lock(p);
    }
}
static int dormant_unchanged(struct job* j,unsigned round){
    unsigned char mem[STRIDE],expect[STRIDE];
    memset(expect,0xa5,sizeof expect);
    for(unsigned i=0;i<16;++i)put(expect+16+4*i,seed(round,j->id,i));
    if(j->start||j->end||!nx_vm_copy_from_guest(mem,j->ea-16,sizeof mem)||
       memcmp(mem,expect,sizeof mem))return 0;
    for(unsigned i=0;i<sizeof local[j->id];++i)
        if(local[j->id][i]!=(i>=0x300&&i<0x310?0x5a:0))return 0;
    return 1;
}
int nx_compute_reuse_test(void){
    int mapped=nx_dma_range_rw(BASE,3*STRIDE);
    printf("BULK_REUSE_MAPPED=%s\n",mapped?"PASS":"FAIL");
    if(!mapped)return 0;
    struct bulk_pool pool={0};
    pthread_attr_t attr;pthread_t threads[3];struct bulk_arg args[3];
    if(pthread_mutex_init(&pool.lock,NULL)||pthread_cond_init(&pool.cv,NULL)||
       pthread_attr_init(&attr)||pthread_attr_setstacksize(&attr,2*1024*1024))abort();
    uint64_t startup=now();
    for(unsigned i=0;i<3;++i){
        args[i]=(struct bulk_arg){&pool,i};
        if(pthread_create(&threads[i],&attr,bulk_worker,&args[i]))abort();
    }
    pthread_attr_destroy(&attr);
    wait_for(&pool.ready,3);
    printf("BULK_REUSE_START workers=3 ready_ns=%" PRIu64 " PASS\n",now()-startup);
    unsigned waves=0,leaves=0,dormant=0;
    int ok=1;
    for(unsigned w=0;w<BULK_WAVES;++w){
        unsigned n=1+w%3,first=(w/3)%3,mask=0,round=80+w;
        for(unsigned i=0;i<n;++i)mask|=1u<<((first+i)%3);
        for(unsigned i=0;i<3;++i){
            pool.j[i]=(struct job){.id=i,.ea=BASE+i*STRIDE+16};
            if(!prepare(&pool.j[i],round)){ok=0;break;}
        }
        if(!ok)break;
        bulk_lock(&pool);
        __atomic_store_n(&pool.done,0,__ATOMIC_RELEASE);
        pool.mask=mask;
        ++pool.epoch;
        uint64_t begin=now();
        if(pthread_cond_broadcast(&pool.cv))abort();
        bulk_unlock(&pool);
        wait_for(&pool.done,3);
        // Includes completion polling, unlike the worker execution intervals.
        uint64_t elapsed=now()-begin;
        for(unsigned i=0;i<3;++i){
            struct job* j=&pool.j[i];
            if((mask>>i)&1){
                int pass=verify(j,round);
                ok &= pass;
                printf("BULK_REUSE_JOB wave=%u id=%u start_ns=%" PRIu64 " end_ns=%" PRIu64 " %s\n",
                    w,i,j->start-begin,j->end-begin,pass?"PASS":"FAIL");
                ++leaves;
            }else{
                int pass=dormant_unchanged(j,round);
                ok &= pass;
                printf("BULK_REUSE_IDLE wave=%u id=%u %s\n",w,i,pass?"PASS":"FAIL");
                ++dormant;
            }
        }
        printf("BULK_REUSE_WAVE=%u mask=%u active=%u elapsed_ns=%" PRIu64 " %s\n",
                w,mask,n,elapsed,ok?"PASS":"FAIL");
        if(!ok)break;
        ++waves;
    }
    uint64_t drain=now();
    bulk_lock(&pool);
    pool.stop=1;
    if(pthread_cond_broadcast(&pool.cv))abort();
    bulk_unlock(&pool);
    for(unsigned i=0;i<3;++i)if(pthread_join(threads[i],NULL))abort();
    uint64_t drain_ns=now()-drain;
    if(pthread_cond_destroy(&pool.cv)||pthread_mutex_destroy(&pool.lock))abort();
    ok &= waves==BULK_WAVES&&leaves==36&&dormant==18&&
          pool.uses[0]==12&&pool.uses[1]==12&&pool.uses[2]==12;
    printf("BULK_REUSE_DRAIN workers=3 drain_ns=%" PRIu64 " uses=%u/%u/%u %s\n",
        drain_ns,pool.uses[0],pool.uses[1],pool.uses[2],ok?"PASS":"FAIL");
    printf("BULK_REUSE_ROUNDS=%u/18 LEAVES=%u IDLE_CHECKS=%u\n",waves,leaves,dormant);
    return ok;
}
#endif
