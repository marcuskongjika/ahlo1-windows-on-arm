// SPDX-License-Identifier: MPL-2.0
// The sample's log macros, all into the driver's own log
#ifndef _BDD_ERRORLOG_HXX_
#define _BDD_ERRORLOG_HXX_
#include "ahlo.h"
#define A_(x) ((ULONG64)(x))
#define BDD_LOG_ERROR0(M) AhloLog("ERROR " M)
#define BDD_LOG_ERROR1(M,a) AhloLog("ERROR " M, A_(a))
#define BDD_LOG_ERROR2(M,a,b) AhloLog("ERROR " M, A_(a), A_(b))
#define BDD_LOG_ERROR3(M,a,b,c) AhloLog("ERROR " M, A_(a), A_(b), A_(c))
#define BDD_LOG_ERROR4(M,a,b,c,d) AhloLog("ERROR " M, A_(a), A_(b), A_(c), A_(d))
#define BDD_LOG_ERROR5(M,a,b,c,d,e) AhloLog("ERROR " M, A_(a), A_(b), A_(c), A_(d), A_(e))
#define BDD_LOG_WARNING0(M) AhloLog("WARNING " M)
#define BDD_LOG_WARNING1(M,a) AhloLog("WARNING " M, A_(a))
#define BDD_LOG_WARNING2(M,a,b) AhloLog("WARNING " M, A_(a), A_(b))
#define BDD_LOG_WARNING3(M,a,b,c) AhloLog("WARNING " M, A_(a), A_(b), A_(c))
#define BDD_LOG_WARNING4(M,a,b,c,d) AhloLog("WARNING " M, A_(a), A_(b), A_(c), A_(d))
#define BDD_LOG_WARNING5(M,a,b,c,d,e) AhloLog("WARNING " M, A_(a), A_(b), A_(c), A_(d), A_(e))
#define BDD_LOG_ASSERTION0(M) AhloLog("ASSERTION " M)
#define BDD_LOG_ASSERTION1(M,a) AhloLog("ASSERTION " M, A_(a))
#define BDD_LOG_ASSERTION2(M,a,b) AhloLog("ASSERTION " M, A_(a), A_(b))
#define BDD_LOG_ASSERTION3(M,a,b,c) AhloLog("ASSERTION " M, A_(a), A_(b), A_(c))
#define BDD_LOG_ASSERTION4(M,a,b,c,d) AhloLog("ASSERTION " M, A_(a), A_(b), A_(c), A_(d))
#define BDD_LOG_ASSERTION5(M,a,b,c,d,e) AhloLog("ASSERTION " M, A_(a), A_(b), A_(c), A_(d), A_(e))
#define BDD_LOG_LOW_RESOURCE0(M) AhloLog("LOW_RESOURCE " M)
#define BDD_LOG_LOW_RESOURCE1(M,a) AhloLog("LOW_RESOURCE " M, A_(a))
#define BDD_LOG_LOW_RESOURCE2(M,a,b) AhloLog("LOW_RESOURCE " M, A_(a), A_(b))
#define BDD_LOG_LOW_RESOURCE3(M,a,b,c) AhloLog("LOW_RESOURCE " M, A_(a), A_(b), A_(c))
#define BDD_LOG_LOW_RESOURCE4(M,a,b,c,d) AhloLog("LOW_RESOURCE " M, A_(a), A_(b), A_(c), A_(d))
#define BDD_LOG_LOW_RESOURCE5(M,a,b,c,d,e) AhloLog("LOW_RESOURCE " M, A_(a), A_(b), A_(c), A_(d), A_(e))
#define BDD_ASSERT(e) { if (!(e)) AhloLog("CHECK FAILED: %s", #e); }
#define BDD_ASSERT_CHK(e) BDD_ASSERT(e)
#endif
