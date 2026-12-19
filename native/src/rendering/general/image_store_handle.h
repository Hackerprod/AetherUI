#pragma once
#include "../html_ltr/image_registry.h"
#include <aether/aether_text_host.h>
// Handle opaco del almacen de imagenes de la ruta general (T4.6). Privado del nucleo.
struct aether_image_store_s { aether::rendering::html_ltr::ImageRegistry registry; };
