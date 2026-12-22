#include "benchmark.h"
#include "test.h"

int main(void)
{
    dp_io_session session = {0};
    char error[128];
    dp_request_state state = DP_REQUEST_IDLE;
    CHECK(!dp_async_completion_transition(&state));
    CHECK(dp_async_issue_transition(&state, true, ERROR_SUCCESS) == DP_ISSUE_ACCEPTED);
    CHECK(state == DP_REQUEST_WAITING);
    CHECK(dp_async_issue_transition(&state, true, ERROR_SUCCESS) == DP_ISSUE_INVALID);
    CHECK(dp_async_completion_transition(&state) && state == DP_REQUEST_IDLE);
    CHECK(!dp_async_completion_transition(&state));
    CHECK(dp_async_issue_transition(&state, false, ERROR_IO_PENDING) == DP_ISSUE_ACCEPTED);
    CHECK(dp_async_completion_transition(&state)); /* Includes aborted/failed packets. */
    CHECK(dp_async_issue_transition(&state, false, ERROR_ACCESS_DENIED) == DP_ISSUE_REJECTED);
    CHECK(state == DP_REQUEST_IDLE && !dp_async_completion_transition(&state));
    CHECK(dp_async_issue_transition(NULL, true, ERROR_SUCCESS) == DP_ISSUE_INVALID);
    CHECK(!dp_async_completion_transition(NULL));
    CHECK(dp_async_expects_packet(true, ERROR_SUCCESS));
    CHECK(dp_async_expects_packet(false, ERROR_IO_PENDING));
    CHECK(!dp_async_expects_packet(false, ERROR_ACCESS_DENIED));
    CHECK(!dp_async_expects_packet(false, ERROR_HANDLE_EOF));
    CHECK(!dp_async_expects_packet(false, ERROR_OPERATION_ABORTED));
    CHECK(dp_async_sample_room(0, 0, 4));
    CHECK(dp_async_sample_room(1, 2, 4));
    CHECK(!dp_async_sample_room(1, 3, 4));
    CHECK(!dp_async_sample_room(4, 0, 4));
    CHECK(!dp_async_sample_room(5, 0, 4));
    CHECK(!dp_async_sample_room(0, UINT64_MAX, 4));
    CHECK(!dp_async_sample_room(0, 0, 0));
    session.outstanding = 1;
    CHECK(!dp_io_close(&session, error, sizeof(error)));
    CHECK(session.outstanding == 1); /* Cleanup must not pretend it drained. */
    session.outstanding = 0;
    CHECK(dp_io_close(&session, error, sizeof(error)));
    return EXIT_SUCCESS;
}
