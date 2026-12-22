#include "test.h"
#include "verify_fixture.h"
static bool allocation_failure,release_failure,uncleared_buffer;
static SIZE_T allocated_size;
static void *mock_allocate(void *address,SIZE_T size,DWORD allocation,DWORD protect)
{ allocated_size=size; return allocation_failure ? NULL : VirtualAlloc(address,size,allocation,protect); }
static BOOL mock_release(void *address,SIZE_T size,DWORD type)
{
    for (SIZE_T i=0; i<allocated_size; ++i) { if (((unsigned char*)address)[i]!=0) { uncleared_buffer=true; break; } }
    BOOL result=VirtualFree(address,size,type); if (release_failure) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; } return result;
}
#define VirtualAlloc mock_allocate
#define VirtualFree mock_release
#include "../src/integrity_engine.c"

int main(void)
{
    dp_verify_report *r=calloc(1,sizeof(*r)); CHECK(r!=NULL);
    dp_verify_options o; dp_verify_backend b; verify_fake v;
    verify_fixture(&o,&b,&v); dp_verify_execute(&o,&b,r);
    CHECK(r->exit_code==0 && r->matching==8192 && r->compared==8192 && r->writes.reserved==8192 && r->writes.attempted==8192 && r->writes.successful==8192);
    CHECK(r->passes[0].read_complete==8192 && r->passes[0].write_latency.count==2 && r->passes[0].write_latency.sum_ticks==22 && r->cleanup_verified && !v.unsafe);
    verify_fixture(&o,&b,&v); o.passes=3; o.max_write=o.size*3; dp_verify_execute(&o,&b,r);
    CHECK(r->exit_code==0 && r->successful_passes==3 && r->writes.reserved==24576 && v.opens==3 && v.closes==3 && !v.unsafe);
    verify_fixture(&o,&b,&v); o.size=o.max_write=4608; dp_verify_execute(&o,&b,r);
    CHECK(r->exit_code==0 && v.writes==2 && v.reads==2 && r->matching==4608);
    verify_fixture(&o,&b,&v); o.confirmed=false; dp_verify_execute(&o,&b,r); CHECK(r->exit_code==5 && v.opens==0 && r->writes.attempted==0);
    verify_fixture(&o,&b,&v); o.max_write=4096; dp_verify_execute(&o,&b,r); CHECK(r->outcome==DP_VERIFY_BUDGET && v.opens==0 && r->writes.planned==8192);
    verify_fixture(&o,&b,&v); o.passes=2; dp_verify_execute(&o,&b,r); CHECK(r->outcome==DP_VERIFY_BUDGET && v.opens==0);
    for (unsigned int scenario=VF_BIT; scenario<=VF_ALIGNMENT; ++scenario) {
        verify_fixture(&o,&b,&v); v.scenario=(enum verify_scenario)scenario;
        if (scenario==VF_STALE_SECOND) { o.passes=3; o.max_write=o.size*3; }
        if (scenario>=VF_HOT_WRITE && scenario<=VF_MONITOR_READ) { o.temperature_limit=65; }
        if (scenario==VF_RECOVER) { o.rereads=2; o.max_rereads=1; }
        if (scenario==VF_HEALTH_CLOSE) { o.no_health=false; }
        dp_verify_execute(&o,&b,r);
        CHECK(r->exit_code!=0 && !v.unsafe && !v.writer && !v.reader && !v.guard);
        CHECK(r->writes.reserved<=o.max_write && r->writes.attempted<=r->writes.reserved && r->writes.transferred<=r->writes.attempted && r->writes.successful<=r->writes.transferred);
        CHECK(r->matching+r->mismatched==r->compared && r->compared<=r->writes.planned);
        if (scenario==VF_BIT || scenario==VF_MULTIPLE || scenario==VF_BLOCK || scenario==VF_OFFSET || scenario==VF_RECOVER || scenario==VF_STALE_SECOND) { CHECK(r->outcome==DP_VERIFY_MISMATCH && r->exit_code==7 && r->record_count!=0); }
        if (scenario==VF_BIT) { CHECK(r->mismatched==1 && r->first_mismatch==17 && r->records[0].bits==1 && r->matching==4095); }
        if (scenario==VF_MULTIPLE) { CHECK(r->mismatched==3 && r->records[0].bits==4); }
        if (scenario==VF_BLOCK) { CHECK(r->mismatched==4096 && r->records[0].bits==32768 && r->records[0].sample_count==8); }
        if (scenario==VF_STALE_SECOND) { CHECK(r->successful_passes==1 && r->failed_passes==1 && r->skipped_passes==1 && r->writes.attempted==16384); }
        if (scenario==VF_PARTIAL_WRITE || scenario==VF_WRITE_ERROR) { CHECK(r->writes.reserved==4096 && r->writes.transferred==2048 && r->writes.successful==0 && v.reads==0 && v.flushes==0); }
        if (scenario==VF_PARTIAL_READ || scenario==VF_READ_ERROR) { CHECK(r->passes[0].read_transferred==2048 && r->compared==0 && r->matching==0); }
        if (scenario==VF_FLUSH || scenario==VF_REOPEN || scenario==VF_IDENTITY || scenario==VF_LENGTH_WRITE) { CHECK(v.reads==0 && r->compared==0); }
        if (scenario==VF_LENGTH_READ) { CHECK(r->outcome==DP_VERIFY_LENGTH && r->matching==8192 && r->successful_passes==0); }
        if (scenario==VF_CANCEL_WRITE) { CHECK(r->outcome==DP_VERIFY_CANCELLED && r->writes.successful==4096 && v.reads==0); }
        if (scenario==VF_CANCEL_READ) { CHECK(r->outcome==DP_VERIFY_CANCELLED && r->matching==4096); }
        if (scenario==VF_HOT_WRITE || scenario==VF_MONITOR_WRITE) { CHECK(r->writes.attempted==0 && v.polls==1); }
        if (scenario==VF_HOT_READ || scenario==VF_MONITOR_READ) { CHECK(r->writes.successful==8192 && v.reads==0 && v.polls>=2); }
        if (scenario==VF_RECOVER) { CHECK(r->mismatched==1 && r->matching==4095 && r->passes[0].reread_requests==1 && r->passes[0].reread_matching==4096); }
        if (scenario==VF_BAD_COUNT) { CHECK(r->invalid_transfer_count && r->writes.attempted==4096 && r->writes.transferred==0); }
        if (scenario==VF_CLOSE || scenario==VF_HEALTH_CLOSE) { CHECK(r->outcome==DP_VERIFY_CLEANUP && !r->cleanup_verified); }
        if (scenario==VF_OPEN || scenario==VF_ALIGNMENT || scenario==VF_HEALTH_CLOSE || scenario==VF_PROGRESS) { CHECK(r->writes.attempted==0); }
    }
    verify_fixture(&o,&b,&v); allocation_failure=true; dp_verify_execute(&o,&b,r); allocation_failure=false;
    CHECK(r->exit_code==4 && r->writes.attempted==0 && v.closes==1 && r->cleanup_verified);
    verify_fixture(&o,&b,&v); release_failure=true; dp_verify_execute(&o,&b,r); release_failure=false;
    CHECK(r->outcome==DP_VERIFY_CLEANUP && !r->cleanup_verified && v.closes==1);
    verify_fixture(&o,&b,&v); v.clock_failure_after_write=true; dp_verify_execute(&o,&b,r);
    CHECK(r->outcome==DP_VERIFY_SETUP && r->writes.reserved==4096 && r->writes.transferred==4096 && r->writes.successful==4096 && v.reads==0 && r->cleanup_verified);
    verify_fixture(&o,&b,&v); v.scenario=VF_BIT; v.clock_failure_after_compare=true; dp_verify_execute(&o,&b,r);
    CHECK(r->outcome==DP_VERIFY_MISMATCH && r->exit_code==7 && r->mismatched==1 && r->secondary_outcome==DP_VERIFY_SETUP && r->cleanup_verified);
    verify_fixture(&o,&b,&v); v.cancel=true; dp_verify_execute(&o,&b,r);
    CHECK(r->exit_code==130 && v.opens==0 && r->writes.attempted==0 && r->cleanup_verified && r->passes[0].cleanup_verified);
    CHECK(!uncleared_buffer);
    free(r); (void)puts("VERIFY_ENGINE_DATA_WRITES=0 (all storage I/O simulated)"); return EXIT_SUCCESS;
}
