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
static unsigned char local[2][SPU_LS_SIZE] __attribute__((aligned(16)));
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
