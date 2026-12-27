#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <gbinder.h>

#define SET_ACTIVE_CONFIG 25
#define GET_ACTIVE_CONFIG 26
#define GET_CONFIG_COUNT  27

int main(int argc, char **argv) {
    GBinderServiceManager *sm = gbinder_servicemanager_new("/dev/vndbinder");
    if (!sm) { printf("no vndbinder sm\n"); return 1; }

    int status = 0;
    GBinderRemoteObject *obj = gbinder_servicemanager_get_service_sync(sm, "display.qservice", &status);
    if (!obj) { printf("no display.qservice status=%d\n", status); return 1; }

    GBinderClient *client = gbinder_client_new(obj, "android.display.IQService");
    GBinderWriter w;
    GBinderReader r;
    GBinderLocalRequest *req;
    GBinderRemoteReply *reply;
    int32_t val = -1;

    /* GET_CONFIG_COUNT */
    req = gbinder_client_new_request(client);
    gbinder_local_request_init_writer(req, &w);
    gbinder_writer_append_int32(&w, 0);
    reply = gbinder_client_transact_sync_reply(client, GET_CONFIG_COUNT, req, &status);
    gbinder_local_request_unref(req);
    if (reply && status == 0) {
        gbinder_remote_reply_init_reader(reply, &r);
        gbinder_reader_read_int32(&r, &val);
        printf("config_count=%d (status=%d)\n", val, status);
        gbinder_remote_reply_unref(reply);
    } else {
        printf("GET_CONFIG_COUNT failed status=%d\n", status);
    }

    /* GET_ACTIVE_CONFIG */
    req = gbinder_client_new_request(client);
    gbinder_local_request_init_writer(req, &w);
    gbinder_writer_append_int32(&w, 0);
    reply = gbinder_client_transact_sync_reply(client, GET_ACTIVE_CONFIG, req, &status);
    gbinder_local_request_unref(req);
    if (reply && status == 0) {
        gbinder_remote_reply_init_reader(reply, &r);
        gbinder_reader_read_int32(&r, &val);
        printf("active_config_before=%d\n", val);
        gbinder_remote_reply_unref(reply);
    } else {
        printf("GET_ACTIVE_CONFIG failed status=%d\n", status);
    }

    if (argc > 1) {
        int target = atoi(argv[1]);
        req = gbinder_client_new_request(client);
        gbinder_local_request_init_writer(req, &w);
        gbinder_writer_append_int32(&w, target);
        gbinder_writer_append_int32(&w, 0);
        reply = gbinder_client_transact_sync_reply(client, SET_ACTIVE_CONFIG, req, &status);
        gbinder_local_request_unref(req);
        int32_t ret = -1;
        if (reply) {
            gbinder_remote_reply_init_reader(reply, &r);
            gbinder_reader_read_int32(&r, &ret);
            gbinder_remote_reply_unref(reply);
        }
        printf("SET_ACTIVE_CONFIG(%d) status=%d ret=%d\n", target, status, ret);

        /* Read back */
        req = gbinder_client_new_request(client);
        gbinder_local_request_init_writer(req, &w);
        gbinder_writer_append_int32(&w, 0);
        reply = gbinder_client_transact_sync_reply(client, GET_ACTIVE_CONFIG, req, &status);
        gbinder_local_request_unref(req);
        if (reply && status == 0) {
            gbinder_remote_reply_init_reader(reply, &r);
            gbinder_reader_read_int32(&r, &val);
            printf("active_config_after=%d\n", val);
            gbinder_remote_reply_unref(reply);
        }
    }

    gbinder_client_unref(client);
    gbinder_servicemanager_unref(sm);
    return 0;
}
