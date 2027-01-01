/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DESCRIPTOR_READER_IMAGE_READER_H
#define DESCRIPTOR_READER_IMAGE_READER_H


#include "obj_reader.h"


class image_reader_t : public obj_reader_t {
	static image_reader_t the_instance;

	image_reader_t() { register_reader(); }
public:
	static image_reader_t* instance() { return &the_instance; }

	obj_type get_type() const OVERRIDE { return obj_image; }
	char const* get_type_name() const OVERRIDE { return "image"; }
	obj_desc_t* read_node(FILE*, obj_node_info_t&) OVERRIDE;
	void register_obj(obj_desc_t*&) OVERRIDE;
};


// fork: the picture at double size that an image may have as its child; an older game skips the unknown node
class image2x_reader_t : public obj_reader_t {
	static image2x_reader_t the_instance;

	image2x_reader_t() { register_reader(); }
public:
	static image2x_reader_t* instance() { return &the_instance; }

	obj_type get_type() const OVERRIDE { return obj_image2x; }
	char const* get_type_name() const OVERRIDE { return "image at double size"; }
	obj_desc_t* read_node(FILE*, obj_node_info_t&) OVERRIDE;
};

#endif
