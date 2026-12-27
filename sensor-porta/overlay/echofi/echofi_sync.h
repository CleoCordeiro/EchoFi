/* When the sensor uploads to the cloud and how long it stays awake for it. No network or flash
 * (tested on the PC in host/test_sync.c); echofi_cloud_task.c does the work. One step per second. */
#ifndef ECHOFI_SYNC_H
#define ECHOFI_SYNC_H

#define ECHOFI_CLOUD_HOLD_S 30 /* at most this long awake, per change, waiting to upload */

typedef struct {
    int waited; /* seconds waiting for the current change */
    int gave_up; /* until something new happens */
    int fresh; /* a response arrived with settings not looked at yet */
    int seen; /* door and pending turn-off of the last step */
} echofi_sync_t;

#define ECHOFI_SYNC_INIT                                                                                               \
    {                                                                                                                  \
        0, 0, 0, -100                                                                                                  \
    }

typedef struct {
    int raw; /* magnet reading: 1 open, 0 closed, -1 no pin */
    int door_open; /* confirmed reading */
    int quiet_recheck; /* periodic check that found nothing new */
    int fetching; /* a fetch before turning off is pending or just finished */
    int has_owner;
    int busy; /* a cloud conversation is running */
    int applied_reported;
    int off_pending; /* turn-off or failure still to send */
    int sent_door; /* what the database has */
    int air_busy;
    int wifi;
    int check_due; /* woke up (or has news about an update): talk to the cloud even with nothing new */
} echofi_sync_in_t;

typedef struct {
    int hold; /* worth staying awake */
    int upload; /* start an upload of `raw` now (if it fails to start: echofi_sync_start_failed) */
} echofi_sync_out_t;

/* A conversation ended. confirmation_only: everything went except the confirmation of the settings. */
void echofi_sync_done(echofi_sync_t *s, int ok, int aborted, int fetch_only, int confirmation_only);
/* 1 = look at the settings that came in the response now (they wait while the air conditioner talks). */
int echofi_sync_take_fresh(echofi_sync_t *s, int air_busy);
void echofi_sync_settings_applied(echofi_sync_t *s);
void echofi_sync_start_failed(echofi_sync_t *s);
echofi_sync_out_t echofi_sync_step(echofi_sync_t *s, const echofi_sync_in_t *in);

#endif
