/* Some assertions execute the operations under test. Never compile them out. */
#ifdef NDEBUG
#error "The tests require assertions; remove -DNDEBUG"
#endif
#include <assert.h>
