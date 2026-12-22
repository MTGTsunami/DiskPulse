#include "integrity.h"
#include "test.h"
#include "utils.h"
#include <inttypes.h>

int main(void)
{
    wchar_t directory[260]; dp_verify_options o={0}; dp_verify_backend b; dp_cancel cancel={0};
    dp_verify_report *r=calloc(1,sizeof(*r)); uint64_t actual=0,reserved=0;
    CHECK(r!=NULL && GetCurrentDirectoryW(260,directory)>0 && dp_directory_syntax(directory,directory[0]));
    o.drive=directory[0]; (void)swprintf(o.directory,260,L"%ls",directory); o.confirmed=o.seed_explicit=o.no_health=true;
    o.seed=12345; o.size=65536; o.block_size=4096; o.passes=2; o.max_write=131072;
    CHECK(dp_verify_native_backend(&b,&cancel)); b.progress=NULL;
    dp_verify_execute(&o,&b,r); actual+=r->writes.transferred; reserved+=r->writes.reserved; dp_verify_native_destroy(&b);
    (void)printf("VERIFY_SMOKE_LEDGER_SO_FAR=%" PRIu64 "; reserved=%" PRIu64 "; outcome=%s; error=%u\n",actual,reserved,dp_verify_outcome_name(r->outcome),r->windows_error);
    CHECK(r->exit_code==0 && r->successful_passes==2 && r->compared==131072 && r->matching==131072 && actual==131072 && r->cleanup_verified);
    for (size_t i=0; i<2; ++i) { DWORD error; CHECK(r->passes[i].flushed && r->passes[i].reopened && dp_cleanup_probe(r->passes[i].temporary_path,&error)); }
    o.size=o.max_write=196608; o.block_size=131072; o.passes=1; o.write_through=true;
    CHECK(dp_verify_native_backend(&b,&cancel)); b.progress=NULL;
    dp_verify_execute(&o,&b,r); actual+=r->writes.transferred; reserved+=r->writes.reserved; dp_verify_native_destroy(&b);
    (void)printf("VERIFY_INTEGRATION_BYTES_WRITTEN=%" PRIu64 "; RESERVED=%" PRIu64 "; outcome=%s; error=%u\n",actual,reserved,dp_verify_outcome_name(r->outcome),r->windows_error);
    CHECK(r->exit_code==0 && r->matching==196608 && r->passes[0].write_latency.count==2 && r->passes[0].read_latency.count==2 && r->cleanup_verified);
    CHECK(actual==327680 && reserved==327680); free(r); return EXIT_SUCCESS;
}
