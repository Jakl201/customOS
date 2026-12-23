/* What programs and /bin/init tell each other: messages to the port "sys.init", exit codes of the desktop. */
#pragma once
#define INIT_PORT "sys.init"
enum { INIT_START = 100, INIT_STOP, INIT_RESTART, INIT_RELOAD };   /* s: name of the service; only from uid 0 */
#define SESSION_LOGOUT 40                                         /* the desktop ends because the user has logged out */
#define SESSION_USER 100000                                       /* + uid: this user has logged in */
