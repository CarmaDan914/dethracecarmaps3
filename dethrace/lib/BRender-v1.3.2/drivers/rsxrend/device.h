#ifndef _DEVICE_H_
#define _DEVICE_H_

#ifdef BR_DEVICE_PRIVATE

/*
 * Private state of device
 */
typedef struct br_device {
    /*
     * Dispatch table
     */
    const struct br_device_dispatch* dispatch;

    /*
     * Standard object identifier
     */
    const char* identifier;

    /*
     * Pointer to owning device
     */
    struct br_device* device;

    /*
     * List of objects associated with this device
     */
    void* object_list;

    /*
     * Anchor for all device's resources
     */
    void* res;

    /*
     * Driver-wide template store
     */
    struct device_templates templates;

    /*
     * Device-wide output facility.
     */
    struct br_output_facility* output_facility;

    /*
     * Device-wide renderer facility.
     */
    struct br_renderer_facility* renderer_facility;

    /* Device clut */
    struct br_device_clut* clut;

    /* Shared RSX transfer buffer */
    void* rsx_transfer_mem;
    br_uint_32 rsx_transfer_offset;
    br_uint_32 rsx_transfer_size;
    br_uint_32 rsx_transfer_fence;
    br_uint_32 rsx_transfer_cursor;

    void* rsx_copy_scratch;
    br_uint_32 rsx_copy_scratch_width;
    br_uint_32 rsx_copy_scratch_height;



} br_device;

#endif /* BR_DEVICE_PRIVATE */
#endif /* _DEVICE_H_ */
