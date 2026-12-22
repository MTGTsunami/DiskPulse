#include "integrity.h"
#include "test.h"
#include <string.h>
int main(void)
{
    dp_verify_options o; char error[256]; uint64_t planned;
    const wchar_t *good[]={L"x",L"--verify",L"--drive",L"F",L"--size",L"64M",L"--max-write",L"64M",L"--confirm-write"};
    CHECK(dp_verify_requested(9,good) && dp_verify_parse_cli(9,good,&o,error,sizeof(error)) && o.confirmed && o.size==64*DP_MIB && o.block_size==DP_MIB && o.passes==1);
    CHECK(dp_verify_parse_cli(8,good,&o,error,sizeof(error)) && !o.confirmed);
    const wchar_t *bad[][10]={
        {L"x",L"--verify",L"--drive",L"F",L"--size",L"64M"},
        {L"x",L"--verify",L"--disk",L"1",L"--size",L"64M",L"--max-write",L"64M"},
        {L"x",L"--verify",L"--drive",L"1",L"--size",L"64M",L"--max-write",L"64M"},
        {L"x",L"--verify",L"--drive",L"F",L"--size",L"64M",L"--max-write",L"32M"},
        {L"x",L"--verify",L"--drive",L"F",L"--size",L"18446744073709551616",L"--max-write",L"64M"},
        {L"x",L"--verify",L"--drive",L"F",L"--size",L"64M",L"--max-write",L"64M",L"--scan"},
        {L"x",L"--verify",L"--drive",L"F",L"--size",L"64M",L"--max-write",L"64M",L"--health"},
        {L"x",L"--verify",L"--drive",L"F",L"--size",L"64M",L"--max-write",L"64M",L"--confirm-writes"},
        {L"x",L"--verify",L"--drive",L"F",L"--size",L"64M",L"--max-write",L"64M",L"--json",L"--csv"},
        {L"x",L"--verify",L"--drive",L"F",L"--size",L"64M",L"--max-write",L"64M",L"--passes",L"0"}
    };
    for (size_t i=0; i<sizeof(bad)/sizeof(bad[0]); ++i) { int argc=0; while (argc<10 && bad[i][argc]!=NULL) { ++argc; } CHECK(!dp_verify_parse_cli(argc,bad[i],&o,error,sizeof(error))); }
    const wchar_t *multi[]={L"x",L"--verify",L"--directory",L"F:\\safe",L"--drive",L"F",L"--size",L"4608",L"--max-write",L"13824",L"--passes",L"3",L"--block-size",L"4K",L"--seed",L"18446744073709551615"};
    CHECK(dp_verify_parse_cli(16,multi,&o,error,sizeof(error)) && o.seed==UINT64_MAX && o.seed_explicit && dp_verify_plan(&o,&planned) && planned==13824);
    multi[3]=L"F:\\safe\\..\\other"; CHECK(!dp_verify_parse_cli(16,multi,&o,error,sizeof(error)));
    multi[3]=L"\\\\.\\PhysicalDrive1"; CHECK(!dp_verify_parse_cli(16,multi,&o,error,sizeof(error)));
    multi[3]=L"E:\\safe"; CHECK(!dp_verify_parse_cli(16,multi,&o,error,sizeof(error)));
    multi[3]=L""; CHECK(!dp_verify_parse_cli(16,multi,&o,error,sizeof(error)));
    CHECK(dp_verify_exit(DP_VERIFY_MISMATCH)==7 && dp_verify_exit(DP_VERIFY_CANCELLED)==130 && dp_verify_exit(DP_VERIFY_CLEANUP)==4);
    return EXIT_SUCCESS;
}
