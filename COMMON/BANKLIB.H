/* Adapter for the host wrappers that dccmake generates (B1HOST.C), which include
 * this file by name. Applications include DXSVC.H.
 */
#pragma once
#include "DXSVC.H"

#define bank_library_binding_t lib_binding_t
#define bank_library_call_bound lib_call_bound
#define blfail lib_set_error
#define BL_ARGUMENT LIB_ARGUMENT
#define BL_BOUNDS LIB_BOUNDS
