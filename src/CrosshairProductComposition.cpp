#include "src/Runtime/ProductComposition.h"

#include "src/CrosshairProductExtension.h"

void RegisterBuiltInProductExtensions() {
    CrosshairProduct::RegisterExtension();
}
