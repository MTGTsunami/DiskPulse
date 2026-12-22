#include "scan_device_fixture.h"
int main(void)
{
    dp_scan_options options = {.disk=1,.block_size=4096,.length=8192,.confirmed=true};
    dp_scan_target target; dp_scan_backend backend; dp_cancel cancel = {0}; uint32_t error, bytes; char message[256];
    void *buffer = VirtualAlloc(NULL,8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    CHECK(buffer != NULL);
    CHECK(dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)));
    CHECK(!fake.unsafe && fake.opens==1 && fake.reads==0 && target.verified && target.capacity==DP_MIB);
    CHECK(backend.read(backend.context,0,buffer,512,&bytes,&error) && bytes==512 && fake.reads==1);
    CHECK(backend.read(backend.context,8192-512,buffer,512,&bytes,&error) && fake.reads==2);
    CHECK(!backend.read(backend.context,8192,buffer,512,&bytes,&error));
    CHECK(!backend.read(backend.context,8192-512,buffer,1024,&bytes,&error));
    CHECK(!backend.read(backend.context,DP_MIB-512,buffer,512,&bytes,&error));
    CHECK(!backend.read(backend.context,UINT64_MAX,buffer,512,&bytes,&error));
    CHECK(!backend.read(backend.context,0,(unsigned char*)buffer+1,512,&bytes,&error));
    CHECK(fake.reads==2 && fake.seeks==2); /* Invalid ranges do not even seek. */
    CHECK(dp_scan_device_verify(&options,&target,&backend));
    fake.mismatch=true; CHECK(!dp_scan_device_verify(&options,&target,&backend)); fake.mismatch=false;
    CHECK(dp_scan_device_close(&backend) && fake.closes==1 && dp_scan_device_close(&backend));
    CHECK(backend.cleanup.state==DP_SCAN_CLEANUP_CLOSED && backend.cleanup.opened==1 && backend.cleanup.closed==1);
    memset(&fake,0,sizeof(fake)); options.offset=4096;
    CHECK(dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)));
    CHECK(!backend.read(backend.context,3584,buffer,512,&bytes,&error));
    CHECK(!backend.read(backend.context,12288,buffer,512,&bytes,&error));
    CHECK(!backend.read(backend.context,11776,buffer,1024,&bytes,&error));
    CHECK(!backend.read(backend.context,UINT64_MAX-511,buffer,1024,&bytes,&error));
    CHECK(fake.reads==0 && fake.seeks==0);
    CHECK(backend.read(backend.context,4096,buffer,512,&bytes,&error));
    CHECK(backend.read(backend.context,11776,buffer,512,&bytes,&error));
    options.offset=0; /* Mutating caller configuration cannot widen the cached authorization. */
    CHECK(!backend.read(backend.context,0,buffer,512,&bytes,&error) && fake.reads==2 && fake.seeks==2);
    CHECK(dp_scan_device_close(&backend));
    memset(&fake,0,sizeof(fake)); options.full=true; options.length=0;
    CHECK(dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)));
    CHECK(backend.read(backend.context,0,buffer,512,&bytes,&error));
    CHECK(backend.read(backend.context,DP_MIB-512,buffer,512,&bytes,&error));
    CHECK(!backend.read(backend.context,DP_MIB,buffer,512,&bytes,&error) && fake.seeks==2);
    CHECK(dp_scan_device_close(&backend));
    memset(&fake,0,sizeof(fake)); options.full=false; fake.capacity=(uint64_t)INT64_MAX-511;
    options.offset=fake.capacity-512; options.length=512;
    CHECK(dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)));
    CHECK(backend.read(backend.context,options.offset,buffer,512,&bytes,&error));
    CHECK(!backend.read(backend.context,options.offset,buffer,1024,&bytes,&error) && fake.seeks==1);
    CHECK(dp_scan_device_close(&backend)); options.length=1024;
    CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)));
    memset(&fake,0,sizeof(fake)); options.offset=4096; options.length=8192; options.subdivide=true; options.retries=1;
    options.max_extra_requests=64; options.max_consecutive_errors=16; options.slow_ms=100; options.threshold_count=1; options.thresholds[0]=10;
    CHECK(dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)));
    fake.fail_large_reads=true;
    dp_scan_report *bounded_report=calloc(1,sizeof(*bounded_report)); CHECK(bounded_report!=NULL);
    dp_scan_execute(&options,&target,&backend,bounded_report);
    CHECK(bounded_report->status==DP_SCAN_COMPLETED && bounded_report->good_bytes==8192 && bounded_report->retries!=0 && bounded_report->subdivision_requests!=0);
    CHECK(!fake.unsafe && fake.smallest_read==4096 && fake.largest_read_end==12288);
    free(bounded_report); CHECK(dp_scan_device_close(&backend));
    options.offset=0; options.subdivide=false; options.retries=0;
    memset(&fake,0,sizeof(fake));
    CHECK(dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)));
    dp_health_temperature temperature;
    CHECK(backend.temperature(backend.context,&temperature) && fake.temperature_calls==1 && fake.reads==0 && !fake.unsafe);
    fake.move_during_temperature=true;
    CHECK(!backend.temperature(backend.context,&temperature) && !temperature.identity_verified && temperature.windows_error==ERROR_MEDIA_CHANGED);
    CHECK(!backend.read(backend.context,0,buffer,512,&bytes,&error) && fake.reads==0);
    CHECK(dp_scan_device_close(&backend));
    memset(&fake,0,sizeof(fake));
    CHECK(dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)));
    fake.mismatch=true;
    CHECK(!backend.temperature(backend.context,&temperature) && fake.temperature_calls==0 && fake.reads==0);
    CHECK(dp_scan_device_close(&backend));
    memset(&fake,0,sizeof(fake));
    CHECK(dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)));
    fake.close_failure=true;
    CHECK(!dp_scan_device_close(&backend) && backend.cleanup.state==DP_SCAN_CLEANUP_FAILED && backend.cleanup.opened==1 && backend.cleanup.closed==0 && backend.cleanup.windows_error==ERROR_INVALID_HANDLE);
    memset(&fake,0,sizeof(fake)); fake.denied=true;
    CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && error==ERROR_ACCESS_DENIED && fake.opens==1 && fake.reads==0);
    CHECK(wcscmp(fake.attempted_path,L"\\\\.\\PhysicalDrive1")==0 && target.open_attempted && !target.disk_resolved && !target.number_verified);
    CHECK(backend.cleanup.state==DP_SCAN_CLEANUP_NONE_OPENED && fake.closes==0 && fake.controls==0);
    for (unsigned int failure=0; failure<10; ++failure) {
        memset(&fake,0,sizeof(fake));
        switch (failure) {
        case 0: fake.mismatch=true; break;
        case 1: fake.fail_number=true; break;
        case 2: fake.bad_number_reply=true; break;
        case 3: fake.fail_length=true; break;
        case 4: fake.fail_alignment=true; break;
        case 5: fake.fail_frequency=true; break;
        case 6: fake.fail_allocation=1; break;
        case 7: fake.fail_allocation=2; break;
        case 8: fake.no_metadata=true; break;
        default: fake.bad_geometry=true; fake.close_failure=true; break;
        }
        CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && fake.reads==0 && !fake.unsafe);
        CHECK(backend.context==NULL && backend.read==NULL && !target.verified);
        if (failure==0) { CHECK(target.disk_resolved && target.disk==99 && !target.number_verified && target.identity_state==DP_SCAN_ID_MISMATCH); }
        if (failure==1 || failure==2) { CHECK(!target.disk_resolved && !target.number_verified); }
        if (failure==3) { CHECK(target.disk_resolved && target.disk==1 && !target.number_verified); }
        if (failure==6) { CHECK(fake.opens==0 && backend.cleanup.state==DP_SCAN_CLEANUP_NONE_OPENED); }
        else if (failure==9) {
            CHECK(backend.cleanup.state==DP_SCAN_CLEANUP_FAILED && backend.cleanup.opened==1 && backend.cleanup.closed==0);
            CHECK(backend.cleanup.windows_error==ERROR_INVALID_HANDLE && !dp_scan_device_close(&backend) && fake.closes==1);
        } else { CHECK(fake.opens==1 && fake.closes==1 && backend.cleanup.state==DP_SCAN_CLEANUP_CLOSED); }
    }
    memset(&fake,0,sizeof(fake)); fake.bad_geometry=true;
    CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && fake.reads==0 && fake.closes==1);
    const STORAGE_BUS_TYPE unsupported[] = {BusTypeUsb,BusTypeSata,BusTypeAta,BusTypeSas,BusTypeScsi,BusTypeSd,BusTypeMmc,BusTypeUfs,BusTypeRAID,BusTypeVirtual,BusTypeFileBackedVirtual,BusTypeSpaces,BusTypeiScsi,BusTypeUnknown};
    for (size_t index=0; index<sizeof(unsupported)/sizeof(unsupported[0]); ++index) {
        memset(&fake,0,sizeof(fake)); fake.bus=unsupported[index]; fake.unknown_bus=unsupported[index]==BusTypeUnknown;
        CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && error==ERROR_NOT_SUPPORTED && fake.reads==0 && fake.closes==1 && !fake.unsafe);
    }
    memset(&fake,0,sizeof(fake)); fake.no_metadata=true;
    CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && fake.reads==0 && fake.closes==1);
    memset(&fake,0,sizeof(fake)); fake.bad_version=true;
    CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && fake.reads==0 && fake.closes==1);
    memset(&fake,0,sizeof(fake)); dp_cancel_request(&cancel);
    CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && error==ERROR_OPERATION_ABORTED && fake.opens==0);
    cancel.requested=0;
    memset(&fake,0,sizeof(fake)); options.by_drive=true; options.drive=L'F'; fake.volume=true;
    CHECK(dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && target.volume_scope && target.physical_start==DP_MIB);
    CHECK(dp_scan_device_close(&backend));
    memset(&fake,0,sizeof(fake)); fake.volume=true; fake.resolve_failure=true;
    CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && !target.open_attempted && !target.disk_resolved && fake.opens==0 && fake.closes==0);
    CHECK(backend.cleanup.state==DP_SCAN_CLEANUP_NONE_OPENED);
    memset(&fake,0,sizeof(fake)); fake.volume=true; fake.multiple=true;
    CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && error==ERROR_NOT_SUPPORTED && fake.reads==0);
    memset(&fake,0,sizeof(fake)); options.confirmed=false;
    CHECK(!dp_scan_device_open(&options,&cancel,&target,&backend,&error,message,sizeof(message)) && fake.opens==0);
    CHECK(VirtualFree(buffer,0,MEM_RELEASE));
    (void)puts("SCAN_DEVICE_TEST_STORAGE_WRITES=0; RAW_DEVICE_READS=0 (native calls substituted)");
    return EXIT_SUCCESS;
}
