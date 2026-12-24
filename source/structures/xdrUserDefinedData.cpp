#include "xdrUserDefinedData.h"

#include <cstdlib>

#include <logging/logging.h>
#include <clientserver/protocol.h>
#include <clientserver/errorLog.h>
#include <clientserver/stringUtils.h>
#include <clientserver/xdrlib.h>
#include <clientserver/udaErrors.h>
#include <climits>
#include <structures/xdrReceiveChecks.h>
#include <set>
#include <string>

#include "struct.h"
#include "untransferredFields.h"

// NOTE: sizeUserDefinedData.cpp (udaSizeOfUserDefinedData) mirrors this traversal and its type rules to size the
// payload for access logging. A change to which fields are encoded, or how, must also be made there.

static int recursiveDepth = 0;    // Keep count of recursive calls

// The receiver has no data for this field: say so where the plugin's author can see it, once for each definition
static void warn_not_sent(const XDR* xdrs, const USERDEFINEDTYPE& type, const COMPOUNDFIELD& field, const std::string& reason)
{
    if (xdrs->x_op != XDR_ENCODE) return;
    static thread_local std::set<std::string> warned;
    if (warned.insert(std::string(type.name) + "." + field.name).second) {
        UDA_LOG(UDA_LOG_WARN, "Structure %s is sent without one of its fields. %s\n", type.name, reason.c_str());
    }
}

int xdrUserDefinedData(XDR* xdrs, LOGMALLOCLIST* logmalloclist, LOGSTRUCTLIST* log_struct_list,
                       USERDEFINEDTYPELIST* userdefinedtypelist, USERDEFINEDTYPE* userdefinedtype,
                       void** data, int datacount, int structRank, int* structShape,
                       int index, NTREE** NTree, int protocolVersion, int malloc_source)
{
    // Grow the data tree recursively through pointer elements within individual structures
    // Build a linked list tree structure when receiving data.

    // Sending: data points to the memory location of the structure, defined by userdefinedtype, to be sent
    // Receiving: userdefinedtype contains the definition of the structure to be received.

    int rc = 1, id, loopcount, rank, count, size, passdata = 0, isSOAP;
    int* shape;
    char* p0, * d;
    const char* type;

    char rudtype[MAXELEMENTNAME] = "";        // Received name of the user defined type
    const char* chartype = "char";

    VOIDTYPE* p;            // Type Needs to be the same size as a local pointer, e.g.,  int* on 32 and long long* on 64 bit
    VOIDTYPE* prev = nullptr;    // Pointer to previous structure element (need to manage SOAP data bindings)

    USERDEFINEDTYPE* utype = nullptr;

    NTREE* newNTree = nullptr;
    NTREE* subNTree = nullptr;

    // Flag whether there is Data to Send or Receive

    if (xdrs->x_op == XDR_DECODE) {
        rc = xdr_int(xdrs, &passdata);
    } else {
        passdata = 0;
        if (data != nullptr) passdata = *(int**)data != nullptr;
        rc = xdr_int(xdrs, &passdata);
    }

    if (!passdata) return rc;

    // Refused before any of its fields. A server has looked already, before it began to reply (udaFindRefusedField)
    if (const COMPOUNDFIELD* refused = refused_field(*userdefinedtype)) {
        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", UDA_STRUCTURE_ERR_REFUSED,
                     refused_reason(*userdefinedtype, *refused).c_str());
        return 0;
    }

    // If the recursive depth is too large then perhaps an infinite loop is in play!

    if (recursiveDepth++ > MAXRECURSIVEDEPTH) {
        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999, "Maximum Recursive Depth reached!");
        recursiveDepth--;
        return 0;
    }

    UDA_LOG(UDA_LOG_DEBUG, "Depth: %d\n", recursiveDepth);


    // Allocate HEAP if receiving Data:
    // Size of Structure or atomic type array or scalar is provided by the structure definition (corrected for alignment and architecture)
    // datacount, rank and shape are passed via the argument - it's the number of structure array elements to allocate in a single block
    // Index is the element of the structure array to be received
    // Allocation occurs only when index == 0, i.e. the first time the function is entered. Rank and shape of structured data are captured.
    // Allocation occurs only when datacount > 0, i.e. Must be a Pointer to a User Defined Type Structure: Otherwise it's already
    // allocated - but must add a tree node to the structure element.
    //
    // Child nodes of the same type are branched consequentially

    if (xdrs->x_op == XDR_DECODE) {
        UDA_LOG(UDA_LOG_DEBUG, "index: %d   datacount: %d\n", index, datacount);

        if (index == 0 && datacount > 0) {
            *data = userdefinedtype->size >= 0 ? received_alloc(datacount, static_cast<size_t>(userdefinedtype->size), 0, true) : nullptr;
            if (*data == nullptr) {
                addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999, "Received structured data could not be stored!");
                recursiveDepth--;
                return 0;
            }
            if (structRank > 1 && structShape != nullptr) {
                addMalloc2(logmalloclist, *data, datacount, userdefinedtype->size, userdefinedtype->name, structRank,
                           structShape);
            } else {
                addMalloc(logmalloclist, *data, datacount, userdefinedtype->size, userdefinedtype->name);
            }
            structRank = 0;
        }

        newNTree = (NTREE*)malloc(sizeof(NTREE));        // this is the parent node for the received structure
        if (newNTree == nullptr) {
            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999, "Received structured data could not be stored!");
            recursiveDepth--;
            return 0;
        }
        addMalloc(logmalloclist, (void*)newNTree, 1, sizeof(NTREE), "NTREE");

        *NTree = newNTree;                    // Return the new tree node address

        initNTree(newNTree);
        newNTree->data = nullptr;
        newNTree->userdefinedtype = userdefinedtype;        // preserve Pairing of data and data type

    }

    // Start of the Structure Array Element

    if (xdrs->x_op == XDR_DECODE && *data == nullptr) {    // storage is allocated with the first element of an array
        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999, "Received structured data is not valid!");
        recursiveDepth--;
        return 0;
    }

    p0 = *((char**)data) + static_cast<ptrdiff_t>(index) * userdefinedtype->size;

    if (xdrs->x_op == XDR_DECODE) {
        newNTree->data = (void*)p0;
    }    // Each tree node points to a structure or an atomic array

    // Loop over all structure elements: Send or Receive

    for (int j = 0; j < userdefinedtype->fieldcount; j++) {

        if (j >= userdefinedtype->fieldcount) {
            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999, "Fieldcount Exceeded!");
            break;
        }

        p = (VOIDTYPE*)&p0[userdefinedtype->compoundfield[j].offset];            // the Element's location

        if (xdrs->x_op == XDR_DECODE && userdefinedtype->compoundfield[j].pointer) {    // Initialise
            *p = 0;        // nullptr pointer: to be allocated on heap
        }

        type = nullptr;        // Reset pointer attributes
        d = nullptr;
        count = 0;
        size = 0;
        isSOAP = 0;

        // Element Data by Atomic Type (Use recursion to manage user defined types)
        // Data can be a scalar, an array of fixed and known length or a pointer to an array also of known length

        switch (userdefinedtype->compoundfield[j].atomictype) {

            case UDA_TYPE_FLOAT: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: FLOAT\n");

                if (userdefinedtype->compoundfield[j].pointer) {    // Pointer to Float Data array
                    if (xdrs->x_op == XDR_DECODE) {                 // Allocate Heap for Data Received
                        rc = rc && xdr_int(xdrs, &count);           // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(float), 0, "float", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)d;
                        } else { break; }
                        if (!rc)break;
                    } else {
                        d = (char*)*p;                    // data read from here
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);            // No data to send
                            break;
                        }

                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &rank, &shape);
                        // Assume 0 means No Pointer data to send!

                        // Allocation of pointer data within SOAP is problematic.
                        // Data malloc'd within SOAP are typed "unknown".
                        // Generally, pointer class data are preceded within the data binding structures with integer elements
                        // named __size followed by the name of the element. The value stored by this element is the equivalent
                        // of the count parameter required from findMalloc.
                        //
                        // Other data creators, e.g., XML DOM, also have types "unknown"
                        // In these cases, a best guess is made to the type and count based on expectations and the heap allocated - very unsatisfactory!

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int)*prev;        // the value of __size...
                                size = sizeof(float);
                                type = userdefinedtype->compoundfield[j].type;
                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;            // from the malloc log
                                    int rcount = totalsize % sizeof(float);    // array element count remainder
                                    size = sizeof(float);            // element size
                                    count = totalsize / size;            // array element count

                                    if (rcount != 0) {    // there should be no remainder
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);

                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Type Float Data Heap Allocation not found in log!");
                            break;
                        }

                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }

                    }
                    rc = rc && xdr_vector(xdrs, d, count, sizeof(float), (xdrproc_t)xdr_float);
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {        // Element is a Scalar of fixed size
                        rc = rc && xdr_float(xdrs, (float*)p);
                    } else {                            // Element is an Array of fixed size
                        rc = rc && xdr_vector(xdrs, (char*)p, userdefinedtype->compoundfield[j].count, sizeof(float),
                                              (xdrproc_t)xdr_float);
                    }
                }
                break;
            }

            case UDA_TYPE_DOUBLE: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: DOUBLE\n");

                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to Double Data array
                    if (xdrs->x_op == XDR_DECODE) {                     // Allocate Heap for Data Received
                        rc = rc && xdr_int(xdrs, &count);               // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(double), 0, "double", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)d;                           // Save pointer: data will be written here
                        } else { break; }
                    } else {
                        d = (char*)*p;                                  // data read from here
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);           // No data to send
                            break;
                        }

                        // Assume count of 0 means No Pointer data to send!
                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &rank, &shape);

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int)*prev;        // the value of __size...
                                size = sizeof(double);
                                type = userdefinedtype->compoundfield[j].type;
                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;
                                    int rcount = totalsize % sizeof(double);
                                    size = sizeof(double);
                                    count = totalsize / size;
                                    if (rcount != 0) {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);

                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Type Double Data Heap Allocation not found in log!");
                            break;
                        }

                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }

                    }
                    rc = rc && xdr_vector(xdrs, d, count, sizeof(double),
                                          (xdrproc_t)xdr_double);            // Send or Receive data
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {        // Element is a Scalar of fixed size
                        rc = rc && xdr_double(xdrs, (double*)p);
                    } else {                            // Element is an Array of fixed size
                        rc = rc && xdr_vector(xdrs, (char*)p, userdefinedtype->compoundfield[j].count, sizeof(double),
                                              (xdrproc_t)xdr_double);
                    }
                }
                break;
            }

            case UDA_TYPE_SHORT: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: SHORT\n");

                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to Short Data array
                    if (xdrs->x_op == XDR_DECODE) {                // Allocate Heap for Data
                        rc = rc && xdr_int(xdrs,
                                           &count);            // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(short), 0, "short", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)d;                    // Save pointer: data will be written here
                        } else { break; }
                    } else {
                        d = (char*)*p;                    // data read from here
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);            // No data to send
                            break;
                        }
                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &rank,
                                    &shape);    // Assume count of 0 means No Pointer data to send!

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int)*prev;        // the value of __size...
                                size = sizeof(short);
                                type = userdefinedtype->compoundfield[j].type;
                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;
                                    int rcount = totalsize % sizeof(short);
                                    size = sizeof(short);
                                    count = totalsize / size;
                                    if (rcount != 0) {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified short malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);

                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Short Data Heap Allocation not found in log!");
                            break;
                        }

                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }

                    }
                    rc = rc && xdr_vector(xdrs, d, count, sizeof(short), (xdrproc_t)xdr_short);
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {        // Element is a Scalar
                        rc = rc && xdr_short(xdrs, (short*)p);
                    } else {                            // Element is an Array of fixed size
                        rc = rc && xdr_vector(xdrs, (char*)p, userdefinedtype->compoundfield[j].count, sizeof(short),
                                              (xdrproc_t)xdr_short);
                    }
                }
                break;
            }

            case UDA_TYPE_UNSIGNED_CHAR: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: UNSIGNED_CHAR\n");

                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to Data array
                    if (xdrs->x_op == XDR_DECODE) {                // Allocate Heap for Data
                        rc = rc && xdr_int(xdrs,
                                           &count);            // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(unsigned char), 0, "unsigned char", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)d;                    // Save pointer: data will be written here
                        } else { break; }
                    } else {
                        d = (char*)*p;                    // data read from here
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);            // No data to send
                            break;
                        }
                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &rank,
                                    &shape);    // Assume count of 0 means No Pointer data to send!

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int)*prev;        // the value of __size...
                                size = sizeof(unsigned char);
                                type = userdefinedtype->compoundfield[j].type;
                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;
                                    int rcount = totalsize % sizeof(unsigned char);
                                    size = sizeof(unsigned char);
                                    count = totalsize / size;
                                    if (rcount != 0) {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified unsigned char malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);

                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Unsigned Char Data Heap Allocation not found in log!");
                            break;
                        }

                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }

                    }
                    rc = rc && xdr_vector(xdrs, d, count, sizeof(unsigned char), (xdrproc_t)xdr_u_char);
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {        // Element is a Scalar
                        rc = rc && xdr_u_char(xdrs, (unsigned char*)p);
                    } else {                            // Element is an Array of fixed size
                        rc = rc && xdr_vector(xdrs, (char*)p, userdefinedtype->compoundfield[j].count,
                                              sizeof(unsigned char), (xdrproc_t)xdr_u_char);
                    }
                }
                break;
            }

            case UDA_TYPE_UNSIGNED_SHORT: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: UNSIGNED_SHORT\n");

                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to Data array
                    if (xdrs->x_op == XDR_DECODE) {                // Allocate Heap for Data
                        rc = rc && xdr_int(xdrs,
                                           &count);            // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(unsigned short), 0, "unsigned short", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)d;                    // Save pointer: data will be written here
                        } else { break; }
                    } else {
                        d = (char*)*p;                    // data read from here
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);            // No data to send
                            break;
                        }
                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &rank,
                                    &shape);    // Assume count of 0 means No Pointer data to send!

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int)*prev;        // the value of __size...
                                size = sizeof(unsigned short);
                                type = userdefinedtype->compoundfield[j].type;
                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;
                                    int rcount = totalsize % sizeof(unsigned short);
                                    size = sizeof(unsigned short);
                                    count = totalsize / size;
                                    if (rcount != 0) {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified unsigned short malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);

                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Unsigned Short Data Heap Allocation not found in log!");
                            break;
                        }

                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }

                    }
                    rc = rc && xdr_vector(xdrs, d, count, sizeof(unsigned short), (xdrproc_t)xdr_u_short);
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {        // Element is a Scalar
                        rc = rc && xdr_u_short(xdrs, (unsigned short*)p);
                    } else {                            // Element is an Array of fixed size
                        rc = rc && xdr_vector(xdrs, (char*)p, userdefinedtype->compoundfield[j].count,
                                              sizeof(unsigned short), (xdrproc_t)xdr_u_short);
                    }
                }
                break;
            }

            case UDA_TYPE_INT: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: INT\n");

                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to Integer Data array
                    if (xdrs->x_op == XDR_DECODE) {                // Allocate Heap for Data
                        rc = rc && xdr_int(xdrs,
                                           &count);            // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(int), 0, "int", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)d;                    // Save pointer: data will be written here
                        } else { break; }
                    } else {
                        d = (char*)*p;                    // data read from here
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);            // No data to send
                            break;
                        }
                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &rank,
                                    &shape);    // Assume count of 0 means No Pointer data to send!

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int)*prev;        // the value of __size...
                                size = sizeof(int);
                                type = userdefinedtype->compoundfield[j].type;
                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;
                                    int rcount = totalsize % sizeof(int);
                                    size = sizeof(int);
                                    count = totalsize / size;
                                    if (rcount != 0) {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);

                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Integer Data Heap Allocation not found in log!");
                            break;
                        }

                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }
                    }
                    rc = rc && xdr_vector(xdrs, d, count, sizeof(int), (xdrproc_t)xdr_int);
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {    // Element is a Scalar
                        rc = rc && xdr_int(xdrs, (int*)p);
                    } else {                            // Element is an Array of fixed size
                        rc = rc && xdr_vector(xdrs, (char*)p, userdefinedtype->compoundfield[j].count, sizeof(int),
                                              (xdrproc_t)xdr_int);
                    }
                }
                break;
            }

            case UDA_TYPE_UNSIGNED_INT: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: UNSIGNED INT\n");

                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to Data array
                    if (xdrs->x_op == XDR_DECODE) {                // Allocate Heap for Data
                        rc = rc && xdr_int(xdrs,
                                           &count);            // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(unsigned int), 0, "unsigned int", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)d;                    // Save pointer: data will be written here
                        } else { break; }
                    } else {
                        d = (char*)*p;                    // data read from here
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);            // No data to send
                            break;
                        }
                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &rank,
                                    &shape);    // Assume count of 0 means No Pointer data to send!

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int)*prev;        // the value of __size...
                                size = sizeof(unsigned int);
                                type = userdefinedtype->compoundfield[j].type;
                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;
                                    int rcount = totalsize % sizeof(unsigned int);
                                    size = sizeof(unsigned int);
                                    count = totalsize / size;
                                    if (rcount != 0) {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);
                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Unsigned Integer Data Heap Allocation not found in log!");
                            break;
                        }
                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }
                    }
                    rc = rc && xdr_vector(xdrs, d, count, sizeof(unsigned int), (xdrproc_t)xdr_u_int);
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {    // Element is a Scalar
                        rc = rc && xdr_u_int(xdrs, (unsigned int*)p);
                    } else {                            // Element is an Array of fixed size
                        rc = rc && xdr_vector(xdrs, (char*)p, userdefinedtype->compoundfield[j].count,
                                              sizeof(unsigned int), (xdrproc_t)xdr_u_int);
                    }
                }
                break;
            }

            case UDA_TYPE_LONG64: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: LONG LONG\n");

                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to long long Data array
                    if (xdrs->x_op == XDR_DECODE) {                // Allocate Heap for Data
                        rc = rc && xdr_int(xdrs,
                                           &count);            // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(long long), 0, "long long", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)d;                    // Save pointer: data will be written here
                        } else { break; }
                    } else {
                        d = (char*)*p;                    // data read from here
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);            // No data to send
                            break;
                        }
                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &rank,
                                    &shape);    // Assume count of 0 means No Pointer data to send!

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int)*prev;        // the value of __size...
                                size = sizeof(long long);
                                type = userdefinedtype->compoundfield[j].type;

                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;
                                    int rcount = totalsize % sizeof(long long);
                                    size = sizeof(long long);
                                    count = totalsize / size;
                                    if (rcount != 0) {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);
                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Long Long Data Heap Allocation not found in log!");
                            break;
                        }
                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }
                    }
                    rc = rc && xdr_vector(xdrs, d, count, sizeof(long long), (xdrproc_t)xdr_int64_t);
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {        // Element is a Scalar
                        rc = rc && xdr_int64_t(xdrs, (int64_t*)p);
                    } else {                            // Element is an Array of fixed size
                        rc = rc &&
                             xdr_vector(xdrs, (char*)p, userdefinedtype->compoundfield[j].count, sizeof(long long),
                                        (xdrproc_t)xdr_int64_t);
                    }
                }
                break;
            }

#ifndef __APPLE__
            case UDA_TYPE_UNSIGNED_LONG64: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: UNSIGNED LONG LONG\n");

                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to Data array
                    if (xdrs->x_op == XDR_DECODE) {                // Allocate Heap for Data
                        rc = rc && xdr_int(xdrs,
                                           &count);            // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(unsigned long long), 0, "unsigned long long", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE) d;                    // Save pointer: data will be written here
                        } else break;
                    } else {
                        d = (char*) *p;                    // data read from here
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);            // No data to send
                            break;
                        }
                        findMalloc2(logmalloclist, (void*) p, &count, &size, &type, &rank,
                                    &shape);    // Assume count of 0 means No Pointer data to send!

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                        &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int) *prev;            // the value of __size...
                                size = sizeof(unsigned long long);
                                type = userdefinedtype->compoundfield[j].type;

                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;
                                    int rcount = totalsize % sizeof(unsigned long long);
                                    size = sizeof(unsigned long long);
                                    count = totalsize / size;
                                    if (rcount != 0) {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);
                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Unsigned Long Long Data Heap Allocation not found in log!");
                            break;
                        }
                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*) shape, rank, sizeof(int), (xdrproc_t) xdr_int);
                        }
                    }
                    rc = rc && xdr_vector(xdrs, d, count, sizeof(unsigned long long), (xdrproc_t) xdr_uint64_t);
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {        // Element is a Scalar
                        rc = rc && xdr_uint64_t(xdrs, (uint64_t*) p);
                    } else {                            // Element is an Array of fixed size
                        rc = rc && xdr_vector(xdrs, (char*) p, userdefinedtype->compoundfield[j].count,
                                              sizeof(unsigned long long), (xdrproc_t) xdr_uint64_t);
                    }
                }
                break;
            }
#endif

            case UDA_TYPE_CHAR: {
                UDA_LOG(UDA_LOG_DEBUG, "Type: CHAR\n");
                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to Float Data array
                    if (xdrs->x_op == XDR_DECODE) {                     // Allocate Heap for Data
                        rc = rc && xdr_int(xdrs, &count);               // Count is known from the client's malloc log and passed by the sender
                        if (!rc)break;
                        if (count > 0) {
                            d = received_pointer_array(xdrs, logmalloclist, count, sizeof(char), 1, "char", &rank, &shape);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)d;                           // Save pointer: data will be written here
                        } else { break; }
                    } else {
                        d = (char*)*p;
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);           // No data to send
                            break;
                        }
                        // Assume count of 0 means No Pointer data to send!
                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &rank, &shape);

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                isSOAP = 1;
                                count = (int)*prev;        // the value of __size...
                                size = sizeof(char);
                                type = userdefinedtype->compoundfield[j].type;
                            } else {
                                if (count > 0) {
                                    int totalsize = count * size;
                                    int rcount = totalsize % sizeof(char);
                                    size = sizeof(char);
                                    count = totalsize / size;
                                    if (rcount != 0) {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        } else {
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && (count == 0 || size == 0) &&
                                *p != 0) {        // Assume SOAP string
                                isSOAP = 1;
                                if (d != nullptr) {
                                    int lstr = (int)strlen(d);
                                    if (lstr < MAXSOAPSTACKSTRING) {
                                        count = lstr + 1;
                                        size = sizeof(char);
                                        type = userdefinedtype->compoundfield[j].type;
                                    }
                                    convertNonPrintable2(d); // Remove obvious garbage (bug - non initialised...?)
                                }
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);
                        if (!rc)break;

                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Char Data Heap Allocation not found in log!");
                            break;
                        }
                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }
                    }

                    rc = rc && xdr_int(xdrs, &isSOAP);    // synchronise XDR function calls
                    if (!rc) break;

                    if (isSOAP) {    // char* is a C String in gSOAP
                        if (xdrs->x_op == XDR_ENCODE) {
                            int sl = (int)strlen(d);
                            if (sl > count) {
                                d[count - 1] = '\0';    // Terminate
                            }
                        }
                        rc = rc && WrapXDRString(xdrs, d, count);
                        isSOAP = 0;
                    } else {
                        rc = rc && xdr_vector(xdrs, d, count, sizeof(char), (xdrproc_t)xdr_char);
                    }
                    if (!rc) break;

                } else {
                    if (userdefinedtype->compoundfield[j].rank == 0) {    // Element is a Scalar
                        rc = rc && xdr_char(xdrs, (char*)p);
                    } else {
                        // Element is an Array of fixed size
                        rc = rc && xdr_vector(xdrs, (char*)p, userdefinedtype->compoundfield[j].count, sizeof(char),
                                              (xdrproc_t)xdr_char);
                    }
                    if (!rc) break;
                }
                break;
            }

            case UDA_TYPE_STRING2: {                                      // Array of char terminated by \0
                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to string array
                    if (xdrs->x_op == XDR_DECODE) {                     // Allocate Heap for Data
                        rc = rc && xdr_int(xdrs, &count);               // Count is known from the client's malloc log and passed by the sender
                        if (count > 0) {
                            d = received_alloc(count, sizeof(char), 1);
                            if (d == nullptr) {
                                rc = 0;
                                break;
                            }
                            addMalloc(logmalloclist, (void*)d, count, sizeof(char), "STRING");
                            *p = (VOIDTYPE)d;                           // Save pointer: data will be written here
                        } else { break; }
                    } else {
                        d = (char*)*p;
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);           // No data to send
                            break;
                        }

                        if (malloc_source == UDA_MALLOC_SOURCE_DOM) {         // Bad address range?
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);           // No data to send
                            break;
                        }

                        findMalloc(logmalloclist, (void*)p, &count, &size, &type);     // Assume 0 means No Pointer data to send!

                        if (malloc_source == UDA_MALLOC_SOURCE_DOM && (count == 0 || size == 0) && d != nullptr) {
                            int lstr = (int)strlen(d);
                            if (lstr < MAXSOAPSTACKSTRING) {
                                count = lstr + 1;
                                size = sizeof(char);
                                type = userdefinedtype->compoundfield[j].type;
                            }
                        }

                        if (count == 1 && STR_EQUALS(type, "unknown")) {
                            int lstr = (int)strlen(d);
                            count = size;
                            size = sizeof(char);
                            if (malloc_source == UDA_MALLOC_SOURCE_DOM && lstr > count - 1 && lstr < MAXSOAPSTACKSTRING) {
                                count = lstr + 1;            // A bug in xml DOM?
                            }
                        }

                        rc = rc && xdr_int(xdrs, &count);

                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "String Data Heap Allocation not found in log!");
                            break;
                        }
                    }

                    if (count > 0) rc = rc && WrapXDRString(xdrs, d, count);
                } else {
                    if (userdefinedtype->compoundfield[j].rank == 1) {        // Element is a Regular String
                        rc = rc && WrapXDRCharRow(xdrs, (char*)p, userdefinedtype->compoundfield[j].count,
                                                      userdefinedtype->compoundfield[j].count);
                    } else {
                        // Element is an Array of Strings of fixed max size
                    }
                }
                break;
            }

            // String handling is complicated ...

            // Strings with a Fixed Length:        Rank >= 1, Pointer = FALSE    (Convention)
            // Strings with a Non-Fixed Length: Rank  = 0, Pointer = TRUE
            // If the number of strings is arbitrary then the type is STRING* rather than STRING

            // Strings:
            //    char *p          single scalar string of arbitrary length         => rank = 0, pointer = 1, type STRING
            //    char **p;     arbitrary number array of strings of arbitrary length     => rank = 0, pointer = 1, type STRING*
            //    char p[int]     single scalar string of fixed length             => rank = 1, pointer = 0, type STRING
            //    char *p[int]     fixed number array of strings of arbitrary length     => rank = 1, pointer = 0, type STRING*
            //    char p[int][int] fixed number array of strings of fixed length         => rank = 2, pointer = 0, type STRING

            case UDA_TYPE_STRING: {                    // Array of char terminated by \0
                UDA_LOG(UDA_LOG_DEBUG, "Type: STRING\n");

                char** strarr;
                int nstr = 0, istr;
                if (userdefinedtype->compoundfield[j].pointer) {        // Pointer to string array
                    if (xdrs->x_op == XDR_DECODE) {                // Allocate Heap for Data

                        if (STR_EQUALS(userdefinedtype->compoundfield[j].type, "STRING *")) {
                            rc = rc && xdr_int(xdrs, &nstr);        // Number of strings
                            if (nstr > 0) {
                                auto str = (char**)received_alloc(nstr, sizeof(char*), 0, true);
                                if (str == nullptr) {
                                    rc = 0;
                                    break;
                                }
                                addMalloc(logmalloclist, (void*)str, nstr, sizeof(char*), "STRING *");
                                for (istr = 0; istr < nstr; istr++) {
                                    rc = rc && xdr_int(xdrs, &count);
                                    if (!rc || count < 0) {    // a length from the wire: refuse a negative one
                                        rc = 0;
                                        break;
                                    }
                                    if (count > 0) {
                                        d = received_alloc(count, sizeof(char), 1);
                                        if (d == nullptr) {
                                            rc = 0;
                                            break;
                                        }
                                        addMalloc(logmalloclist, (void*)d, count, sizeof(char), "char");
                                        rc = rc && WrapXDRString(xdrs, d, count);
                                        str[istr] = d;
                                    }
                                }
                                *p = (VOIDTYPE)str;
                            }
                            break;
                        }

                        rc = rc && xdr_int(xdrs,
                                           &nstr);            // nstr (count) is known from the client's malloc log and passed by the sender
                        if (nstr > 0) {
                            strarr = (char**)received_pointer_array(xdrs, logmalloclist, nstr, sizeof(char*), 0, "STRING", &rank, &shape,
                                                           true);
                            if (strarr == nullptr) {
                                rc = 0;
                                break;
                            }
                            *p = (VOIDTYPE)strarr;                // Save pointer: First String will be written here
                            for (istr = 0;
                                 istr < nstr; istr++) {            // Receive individual String lengths, then the string
                                rc = rc && xdr_int(xdrs, &count);
                                if (rc && count < 0) rc = 0;    // a length from the wire: refuse a negative one
                                if (!rc) {
                                    strarr[istr] = nullptr;
                                    break;
                                }
                                strarr[istr] = received_alloc(count, sizeof(char), 1);
                                if (strarr[istr] == nullptr) {
                                    rc = 0;
                                    break;
                                }
                                addMalloc(logmalloclist, (void*)strarr[istr], count, sizeof(char), "STRING");
                                rc = rc && WrapXDRString(xdrs, strarr[istr], count);
                                if (rank == 0 && nstr == 1) {
                                    *p = (VOIDTYPE)strarr[0];
                                }
                            }
                        } else { break; }
                    } else {

                        if (STR_EQUALS(userdefinedtype->compoundfield[j].type, "STRING *")) {
                            char** str = (char**)*p;
                            findMalloc(logmalloclist, (void*)&str, &nstr, &size, &type);
                            rc = rc && xdr_int(xdrs, &nstr);        // Number of strings
                            if (nstr > 0) {
                                for (istr = 0; istr < nstr; istr++) {
                                    findMalloc(logmalloclist, (void*)&str[istr], &count, &size, &type);
                                    rc = rc && xdr_int(xdrs, &count);
                                    if (count > 0) {
                                        d = (char*)str[istr];
                                        rc = rc && WrapXDRString(xdrs, d, count);
                                    }
                                }
                            }
                            break;
                        }

                        d = (char*)*p;                    // First string in the Array
                        if (d == nullptr) {
                            count = 0;
                            rc = rc && xdr_int(xdrs, &count);            // No data to send
                            break;
                        }

                        findMalloc2(logmalloclist, (void*)p, &nstr, &size, &type, &rank,
                                    &shape);    // Assume 0 means No Pointer data to send!
                        // or heap allocated in external library!

                        // Is this a fixed length array of strings ?

                        if (nstr == 0 && userdefinedtype->compoundfield[j].rank == 1 &&
                            userdefinedtype->compoundfield[j].shape[0] > 0) {
                            rank = 1;
                            nstr = userdefinedtype->compoundfield[j].shape[0];
                            shape = userdefinedtype->compoundfield[j].shape;
                            size = userdefinedtype->compoundfield[j].size;
                        }

                        rc = rc && xdr_int(xdrs, &nstr);            // This many strings to send

                        if ((nstr == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "String Array Data Heap Allocation not found in log!");
                            break;
                        }

                        rc = rc && xdr_int(xdrs, &rank);            // Send Shape of arrays
                        if (rank > 1) {
                            rc = rc && xdr_vector(xdrs, (char*)shape, rank, sizeof(int), (xdrproc_t)xdr_int);
                        }
                        if (rank == 0) {
                            rc = rc && xdr_int(xdrs, &size);            // This length of string
                            rc = rc && WrapXDRString(xdrs, (char*)d, size);
                        } else {
                            strarr = (char**)d;
                            for (istr = 0; istr <
                                           nstr; istr++) {                // Send individual String lengths, then the string itself
                                count = (int)strlen(strarr[istr]) + 1;
                                rc = rc && xdr_int(xdrs, &count);
                                rc = rc && WrapXDRString(xdrs, strarr[istr], count);
                            }
                        }
                    }


                } else {
                    if (userdefinedtype->compoundfield[j].rank >= 1) {        // fixed length Regular Strings
                        if (userdefinedtype->compoundfield[j].rank == 1 &&
                            strcmp(userdefinedtype->compoundfield[j].type, "STRING *") !=
                            0) {    // Element is a Single String
                            rc = rc && WrapXDRCharRow(xdrs, (char*)p, userdefinedtype->compoundfield[j].count,
                                                      userdefinedtype->compoundfield[j].count);
                        } else {                        // Element is a String Array: Treat as Rank 1 array
                            if (userdefinedtype->compoundfield[j].rank == 1 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].type, "STRING *")) {
                                char** str = (char**)p;
                                nstr = userdefinedtype->compoundfield[j].count;        // Number of strings
                                for (istr = 0; istr < nstr; istr++) {
                                    if (xdrs->x_op == XDR_DECODE) {
                                        rc = rc && xdr_int(xdrs, &count);            // Arbitrary String length
                                        if (!rc || count < 0) {    // a length from the wire: refuse a negative one
                                            rc = 0;
                                            break;
                                        }
                                        if (count > 0) {
                                            d = received_alloc(count, sizeof(char), 1);
                                            if (d == nullptr) {
                                                rc = 0;
                                                break;
                                            }
                                            addMalloc(logmalloclist, (void*)d, count, sizeof(char), "STRING");
                                            rc = rc && WrapXDRString(xdrs, d, count);
                                            str[istr] = d;
                                        }                        // Save pointer: data will be written here
                                    } else {
                                        findMalloc(logmalloclist, (void*)&str[istr], &count, &size, &type);
                                        rc = rc && xdr_int(xdrs, &count);
                                        if (count > 0) {
                                            d = (char*)str[istr];
                                            rc = rc && WrapXDRString(xdrs, d, count);
                                        }
                                    }
                                }
                            } else {
                                char* str = (char*)p;
                                int stride = userdefinedtype->compoundfield[j].shape[0];        // String length
                                nstr = 1;
                                for (istr = 1; istr < userdefinedtype->compoundfield[j].rank; istr++) {
                                    nstr = nstr *
                                           userdefinedtype->compoundfield[j].shape[istr];    // Number of strings to send/receive
                                }
                                for (istr = 0;
                                     istr < nstr; istr++) {                    // send/receive individual strings
                                    rc = rc && WrapXDRCharRow(xdrs, &str[istr * stride], stride,
                                                      userdefinedtype->compoundfield[j].count);
                                }
                            }
                        }
                    } else {                            // Element is a Single String of any size
                        if (xdrs->x_op == XDR_DECODE) {            // Allocate Heap for Data
                            rc = rc && xdr_int(xdrs,
                                               &count);            // Count is known from the client's malloc log and passed by the sender
                            if (count > 0) {
                                d = received_alloc(count, sizeof(char), 1);
                                if (d == nullptr) {
                                    rc = 0;
                                    break;
                                }
                                addMalloc(logmalloclist, (void*)d, count, sizeof(char), "STRING");
                                *p = (VOIDTYPE)d;                    // Save pointer: data will be written here
                            } else { break; }
                        } else {
                            d = (char*)*p;
                            if (d == nullptr) {
                                count = 0;
                                rc = rc && xdr_int(xdrs, &count);            // No data to send
                                break;
                            }
                            findMalloc(logmalloclist, (void*)p, &count, &size, &type);        // Assume 0 means No string to send!
                            if (count == 1 &&
                                STR_EQUALS(type, "unknown")) {        // ***** Fix for SOAP sources incomplete!
                                count = size;
                                size = sizeof(char);
                            }
                            rc = rc && xdr_int(xdrs, &count);
                            if ((count == 0 || size == 0) && *p != 0) {
                                addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                             "String Data Heap Allocation not found in log!");
                                break;
                            }
                        }
                        rc = rc && WrapXDRString(xdrs, d, count);
                    }
                }
                break;
            }

            // Atomic Type or User Defined Type => Recursive Send/Receive
            // Scalar or Array of fixed count within a structure
            // Pointer to Scalar or Array
            // For fixed count types, the count is given by the structure definition
            // For pointer types, the count is given by the malloc log

            default: {

                // Send or Receive the Count, Size and Type of the sub-structure (All atomic types except void are trapped before this point)

                UDA_LOG(UDA_LOG_DEBUG, "Type: OTHER - Void Type or Structure\n");

                if (userdefinedtype->compoundfield[j].pointer) {
                    if (xdrs->x_op != XDR_DECODE) {
                        findMalloc2(logmalloclist, (void*)p, &count, &size, &type, &structRank, &structShape);

                        // Interpret an 'unknown' void data type using knowledge of the gSOAP or DOM systems

                        if (type != nullptr && STR_EQUALS(type, "unknown")) {        // arises from a malloc redirection
                            if (malloc_source == UDA_MALLOC_SOURCE_SOAP && j > 0 &&
                                STR_EQUALS(userdefinedtype->compoundfield[j - 1].name, "__size") &&
                                STR_EQUALS(userdefinedtype->compoundfield[j].name,
                                           &userdefinedtype->compoundfield[j - 1].name[6])) {

                                count = (int)*prev;        // the value of __size...
                                size = getsizeof(userdefinedtypelist, userdefinedtype->compoundfield[j].type);
                                type = userdefinedtype->compoundfield[j].type;
                            } else {
                                if (count > 0) {
                                    int totalsize, ssize, rcount;
                                    totalsize = count * size;
                                    if (malloc_source == UDA_MALLOC_SOURCE_DOM &&
                                        STR_EQUALS(userdefinedtype->compoundfield[j].type, "void")) {
                                        ssize = sizeof(char);    // Assume xml void pointer type is to char
                                        type = chartype;
                                    } else {
                                        ssize = getsizeof(userdefinedtypelist, userdefinedtype->compoundfield[j].type);
                                        type = userdefinedtype->compoundfield[j].type;
                                    }

                                    if (ssize > 0) {
                                        rcount = totalsize % ssize;
                                        size = ssize;
                                        count = totalsize / size;
                                        if (rcount != 0) {
                                        }
                                    } else {
                                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                                     "Specified malloc total size not integer multiple!");
                                        count = 0;
                                    }
                                }
                            }
                        }

                        if ((count == 0 || size == 0) && *p != 0) {
                            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                         "Data Heap Allocation not found in log!");
                            break;
                        }

                    }

                    rc = rc && xdr_int(xdrs, &count);    // Not passed with the Structure definition

                    if (count == 0) break;            // Nothing to Send or Receive
                    if (count < 0) {                  // a count from the wire: refuse a negative one
                        rc = 0;
                        break;
                    }

                    loopcount = count;            // Array Count

                    rc = rc && xdr_int(xdrs, &size);        // Structure Size

                    if (xdrs->x_op == XDR_DECODE) {
                        rc = rc && WrapXDRString(xdrs, (char*)rudtype, MAXELEMENTNAME - 1);
                        type = rudtype;
                    } else {
                        rc = rc && WrapXDRString(xdrs, type, MAXELEMENTNAME - 1);
                    }

                    if (protocolVersion >= 7) {
                        rc = rc && xdr_int(xdrs, &structRank);    // Rank of the Structure Array
                        if (structRank > 1) {
                            if (xdrs->x_op == XDR_DECODE) {
                                structShape = rc && structRank <= RECEIVED_RANK_MAX
                                                      ? (int*)received_alloc(structRank, sizeof(int), 0)
                                                      : nullptr;
                                if (structShape == nullptr) {
                                    rc = 0;
                                    break;
                                }
                            }
                            rc = rc &&
                                 xdr_vector(xdrs, (char*)structShape, structRank, sizeof(int), (xdrproc_t)xdr_int);
                            if (xdrs->x_op == XDR_DECODE && !(rc && received_shape_fits(structRank, structShape, count))) {
                                rc = 0;
                                free(structShape);
                                structShape = nullptr;
                                break;
                            }
                        } else {
                            structShape = nullptr;
                        }
                    }

                    UDA_LOG(UDA_LOG_DEBUG, "Pointer: Send or Receive Count: %d, Size: %d, Type: %s\n", count, size, type);

                } else {

                    // Non Pointer types: Heap already allocated (pass 0 count to xdrUserDefinedData)
                    // Size and Type also known. Type cannot be 'void'.

                    addNonMalloc(logmalloclist, (void*)p, userdefinedtype->compoundfield[j].count,
                                 userdefinedtype->compoundfield[j].size, userdefinedtype->compoundfield[j].type);

                    loopcount = userdefinedtype->compoundfield[j].count;
                    count = 0;
                    type = userdefinedtype->compoundfield[j].type;

                    UDA_LOG(UDA_LOG_DEBUG, "Pointer: Send or Receive Count: %d, Size: %d, Type: %s\n",
                              userdefinedtype->compoundfield[j].count, userdefinedtype->compoundfield[j].size,
                              userdefinedtype->compoundfield[j].type);
                }

                // Pointer to structure definition (void type ignored)

                if ((utype = findUserDefinedType(userdefinedtypelist, type, 0)) == nullptr &&
                    strcmp(userdefinedtype->compoundfield[j].type, "void") != 0) {

                    warn_not_sent(xdrs, *userdefinedtype, userdefinedtype->compoundfield[j],
                                  untransferred_reason(userdefinedtype->compoundfield[j]));
                    UDA_LOG(UDA_LOG_DEBUG, "**** Error #1: User Defined Type %s not known!\n",
                              userdefinedtype->compoundfield[j].type);
                    UDA_LOG(UDA_LOG_DEBUG, "structure Name: %s\n", userdefinedtype->name);
                    UDA_LOG(UDA_LOG_DEBUG, "Element Type  : %s\n", userdefinedtype->compoundfield[j].type);
                    UDA_LOG(UDA_LOG_DEBUG, "        Offset: %d\n", userdefinedtype->compoundfield[j].offset);
                    UDA_LOG(UDA_LOG_DEBUG, "        Count : %d\n", userdefinedtype->compoundfield[j].count);
                    UDA_LOG(UDA_LOG_DEBUG, "        Size  : %d\n", userdefinedtype->compoundfield[j].size);

                    break;
                }

                // Must be a known User Defined Type
                // Execute once for each structure array element: count comes either from the malloc log or from the structure definition for non-pointer types
                // A new tree node is used for each array element when receiving

                // When passing linked lists, the parent->child->parent link needs to be detected and blocked when sending.
                // On receiving data, the pointer references can be added back.

                if (utype != nullptr) {

                    // Those who read this element as an atomic type, by the name of its type, would not find a structure
                    if (xdrs->x_op == XDR_DECODE && userdefinedtype->compoundfield[j].atomictype != UDA_TYPE_UNKNOWN &&
                        received_named_size(userdefinedtype->compoundfield[j].type) > 0) {
                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999, "Received structured data is not valid!");
                        rc = 0;
                        break;
                    }

                    // A structure held within this one lies within it, whatever size it was given while the list was received
                    if (xdrs->x_op == XDR_DECODE && !userdefinedtype->compoundfield[j].pointer &&
                        (!received_before_holder(*userdefinedtypelist, utype, userdefinedtype) ||
                         static_cast<long long>(loopcount) * utype->size >
                                 static_cast<long long>(userdefinedtype->size) - userdefinedtype->compoundfield[j].offset)) {
                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999, "Received structured data is not valid!");
                        rc = 0;
                        break;
                    }

                    bool nodes_allocated = false;    // tree nodes for this field
                    for (int i = 0; i < loopcount; i++) {
                        subNTree = nullptr;    // set only if the element has data
                        if (!rc) break;

                        // Has this structure already been sent/received (e.g. in a linked list)

                        id = 0;

                        if (0 && malloc_source == UDA_MALLOC_SOURCE_DOM && xdrs->x_op == XDR_ENCODE &&
                            userdefinedtype->compoundfield[j].pointer) {
                            char* stype;
                            void* heap;
                            heap = p;
                            id = findStructId(heap, &stype, log_struct_list);
                        }

                        if (id == 0) {                        // Only send/receive new structures
                            if (userdefinedtype->compoundfield[j].pointer) {
                                rc = rc && xdrUserDefinedData(xdrs, logmalloclist, log_struct_list,
                                                              userdefinedtypelist, utype,
                                                              (void**)p, count,
                                                              structRank, structShape, i, &subNTree, protocolVersion,
                                                              malloc_source);
                            } else {
                                rc = rc && xdrUserDefinedData(xdrs, logmalloclist, log_struct_list,
                                                              userdefinedtypelist, utype,
                                                              (void**)&p, count,
                                                              structRank, structShape, i, &subNTree, protocolVersion,
                                                              malloc_source);
                            }

                            // Add the new data branch to the tree
                            // If this is the first pass, allocate all loopcount child nodes
                            // dgm 15Nov2011: pre-allocate to avoid performance degradation when tree becomes large

                            if (xdrs->x_op == XDR_DECODE && subNTree != nullptr) {
                                strcpy(subNTree->name, userdefinedtype->compoundfield[j].name);
                                if (!nodes_allocated) {
                                    nodes_allocated = true;
                                    if (newNTree->children == nullptr && newNTree->branches == 0) {
                                        newNTree->children = (NTREE**)received_alloc(
                                                loopcount, sizeof(NTREE*), 0);        // Allocate the node array
                                        if (newNTree->children == nullptr) {
                                            rc = 0;
                                            break;
                                        }
                                        addMalloc(logmalloclist, (void*)newNTree->children, loopcount, sizeof(NTREE*), "NTREE *");
                                    } else {                                    // Multiple branches (user types) originating in the same node
                                        auto old = (VOIDTYPE)newNTree->children;
                                        size_t bytes = 0;
                                        if (static_cast<long long>(newNTree->branches) + loopcount > INT_MAX ||
                                            !received_bytes(static_cast<long long>(newNTree->branches) + loopcount,
                                                            sizeof(NTREE*), 0, &bytes)) {
                                            rc = 0;
                                            break;
                                        }
                                        auto grown = (NTREE**)realloc((void*)old, bytes);    // Individual node addresses remain valid
                                        if (grown == nullptr) {
                                            rc = 0;
                                            break;
                                        }
                                        newNTree->children = grown;
                                        changeMalloc(logmalloclist, old, (void*)newNTree->children,
                                                     newNTree->branches + loopcount, sizeof(NTREE*), "NTREE *");
                                    }
                                }
                                addNTree(newNTree, subNTree);    // Only first call creates new tree node
                            }

                        } else {
                        }

                    }
                    break;

                } else {

                    // Must be a voided atomic type

                    if (REFUSES_UNSIGNED_LONG64 && named_unsigned_long64(type)) {
                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", UDA_STRUCTURE_ERR_REFUSED,
                                     refused_reason(*userdefinedtype, userdefinedtype->compoundfield[j]).c_str());
                        rc = 0;
                        break;
                    }
                    if (gettypeof(type) != UDA_TYPE_UNKNOWN) {
                        char* z = (char*)*p;
                        rc = rc && xdrAtomicData(logmalloclist, xdrs, type, count, size, &z);        // Must be an Atomic Type
                        *p = (VOIDTYPE)z;
                        break;
                    } else {
                        addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                                     "User Defined Type not known!");
                        break;
                    }
                }

                addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999, "Type not known!");
                break;

            }
        }

        if (!rc) {
            addIdamError(UDA_CODE_ERROR_TYPE, "xdrUserDefinedData", 999,
                         "XDR Return Code False => Bad send/receive!");
            recursiveDepth--;
            return rc;
        }

        prev = p;        // Preserve the previous data pointer
    }

    recursiveDepth--;
    return rc;
}

