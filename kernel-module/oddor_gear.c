// SPDX-License-Identifier: GPL-2.0
/*
 * Driver for the ZSC ODDOR-GEAR USB shifter (478a:7353).
 *
 * Most of the code is borrowed from this solution (GPL-2.0):
 * https://github.com/Voten641/oddor-handbrake-linux/blob/main/kernel-module/oddor_handbrake.c
 * Thank you very much, Voten641!
 *
 * It seems that the problem with this device is similar to the one with ODDOR-HANDBRAKE USB handbrake (1021:1888, 102a:1888)
 * https://github.com/Voten641/oddor-handbrake-linux/blob/41bbf8af9e129ae6c46823673ff2281784420f2c/kernel-module/oddor_handbrake.c#L3-L9
 * > Device class is 0xff (vendor specific), but the one interface it exposes
 * > is actually HID (class 3) with a normal report descriptor. usbhid still
 * > won't bind to it though - tried it manually via sysfs, nothing happens,
 * > no error either. So instead of fighting that, we just grab the interface
 * > ourselves by VID/PID and read the interrupt IN endpoint directly.
 * Additionally, the device reports the status in a single bit, rather than as separate buttons?
 *
 * Report is 49 bytes:
 *   byte 0     - u8 bitmask (0-128)
 *                [0 - neutral, 1 - 1st, 2 - 2nd, 4 - 3rd, 8 - 4th, 16 - 5th, 32 - 6th, 64 - 7th, 128 - reverse/8th]
 *   byte 1-48  - static (a sequence of 0 and 255) unused values? They don't change when the lever is moved.
 *
 * We simply read the bitmask byte,
 * calculate the state of the target button,
 * and send a report.
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/usb.h>
#include <linux/usb/input.h>
#include <linux/input.h>

#define ODDOR_URB_BUF_SIZE	64	/* endpoint wMaxPacketSize */
#define ODDOR_REPORT_SIZE	49	/* 1x bitmask byte + 48x static unused values? */

#define ODDOR_NUM_BUTTONS	8

static const struct usb_device_id oddor_table[] = {
    { USB_DEVICE(0x478a, 0x7353) },
    { }
};

static const unsigned int oddor_button_codes[ODDOR_NUM_BUTTONS] = {
    BTN_TRIGGER,
    BTN_THUMB,
    BTN_THUMB2,
    BTN_TOP,
    BTN_TOP2,
    BTN_PINKIE,
    BTN_BASE,
    BTN_BASE2
};

struct oddor_gear {
    struct usb_device *udev;
    struct usb_interface *intf;
    struct input_dev *input;
    struct urb *irq_urb;
    u8 *data;
    dma_addr_t data_dma;
    char phys[64];
};

static void oddor_irq(struct urb *urb)
{
    struct oddor_gear *oddor = urb->context;
    u8 *data = oddor->data;   
    unsigned int bitmask;
    int i, retval;

    switch (urb->status) {
        case 0:
            break;
        case -ECONNRESET:
        case -ENOENT:
        case -ESHUTDOWN:
            /* Interface is being unbound/device unplugged; do not resubmit. */
            return;
        default:
            /* Transient I/O error - keep polling. */
            goto resubmit;
    }
    
    if (urb->actual_length >= ODDOR_REPORT_SIZE) {
        /* only need the first bit */
        bitmask = data[0];
    
        for (i = 0; i < ODDOR_NUM_BUTTONS; i++)
            input_report_key(oddor->input, oddor_button_codes[i], !!(bitmask & (1 << i)));
        input_sync(oddor->input);
    }
resubmit:
    retval = usb_submit_urb(urb, GFP_ATOMIC);
    if (retval)
        dev_err(&oddor->intf->dev,
                "usb_submit_urb failed: %d\n", retval);
}

static int oddor_open(struct input_dev *input)
{
    struct oddor_gear *oddor = input_get_drvdata(input);

    oddor->irq_urb->dev = oddor->udev;
    if (usb_submit_urb(oddor->irq_urb, GFP_KERNEL))
        return -EIO;

    return 0;
}

static void oddor_close(struct input_dev *input)
{
    struct oddor_gear *oddor = input_get_drvdata(input);

    usb_kill_urb(oddor->irq_urb);
}

static int oddor_probe(struct usb_interface *intf,
                       const struct usb_device_id *id)
{
    struct usb_device *udev = interface_to_usbdev(intf);
    struct usb_host_interface *iface_desc = intf->cur_altsetting;
    struct usb_endpoint_descriptor *ep_irq_in = NULL;
    struct oddor_gear *oddor;
    struct input_dev *input;
    size_t path_len;
    int i, error;

    for (i = 0; i < iface_desc->desc.bNumEndpoints; i++) {
        struct usb_endpoint_descriptor *ep =
        &iface_desc->endpoint[i].desc;

        if (usb_endpoint_is_int_in(ep)) {
            ep_irq_in = ep;
            break;
        }
    }
    if (!ep_irq_in)
        return -ENODEV;

    oddor = kzalloc(sizeof(*oddor), GFP_KERNEL);
    if (!oddor)
        return -ENOMEM;

    input = input_allocate_device();
    if (!input) {
        error = -ENOMEM;
        goto fail_alloc;
    }

    oddor->udev = usb_get_dev(udev);
    oddor->intf = intf;
    oddor->input = input;

    oddor->data = usb_alloc_coherent(udev, ODDOR_URB_BUF_SIZE, GFP_KERNEL,
                                     &oddor->data_dma);
    if (!oddor->data) {
        error = -ENOMEM;
        goto fail_data;
    }

    oddor->irq_urb = usb_alloc_urb(0, GFP_KERNEL);
    if (!oddor->irq_urb) {
        error = -ENOMEM;
        goto fail_urb;
    }

    usb_fill_int_urb(oddor->irq_urb, udev,
                     usb_rcvintpipe(udev, ep_irq_in->bEndpointAddress),
                     oddor->data, ODDOR_URB_BUF_SIZE, oddor_irq, oddor,
                     ep_irq_in->bInterval);
    oddor->irq_urb->transfer_dma = oddor->data_dma;
    oddor->irq_urb->transfer_flags |= URB_NO_TRANSFER_DMA_MAP;

    usb_make_path(udev, oddor->phys, sizeof(oddor->phys));
    path_len = strlen(oddor->phys);
    snprintf(oddor->phys + path_len, sizeof(oddor->phys) - path_len,
             "/input0");

    input->name = "ODDOR-GEAR";
    input->phys = oddor->phys;
    usb_to_input_id(udev, &input->id);
    input->dev.parent = &intf->dev;

    input->open = oddor_open;
    input->close = oddor_close;
    input_set_drvdata(input, oddor);

    for (i = 0; i < ODDOR_NUM_BUTTONS; i++)
        input_set_capability(input, EV_KEY, oddor_button_codes[i]);

    error = input_register_device(oddor->input);
    if (error)
        goto fail_register;

    usb_set_intfdata(intf, oddor);
    return 0;

fail_register:
    usb_free_urb(oddor->irq_urb);
fail_urb:
    usb_free_coherent(udev, ODDOR_URB_BUF_SIZE, oddor->data,
                      oddor->data_dma);
fail_data:
    input_free_device(input);
fail_alloc:
    usb_put_dev(oddor->udev);
    kfree(oddor);
    return error;
}

static void oddor_disconnect(struct usb_interface *intf)
{
    struct oddor_gear *oddor = usb_get_intfdata(intf);

    usb_set_intfdata(intf, NULL);
    if (!oddor)
        return;

    input_unregister_device(oddor->input);
    usb_kill_urb(oddor->irq_urb);
    usb_free_urb(oddor->irq_urb);
    usb_free_coherent(oddor->udev, ODDOR_URB_BUF_SIZE, oddor->data,
                      oddor->data_dma);
    usb_put_dev(oddor->udev);
    kfree(oddor);
}
MODULE_DEVICE_TABLE(usb, oddor_table);

static struct usb_driver oddor_driver = {
    .name       = "oddor_gear",
    .probe      = oddor_probe,
    .disconnect = oddor_disconnect,
    .id_table   = oddor_table,
};

module_usb_driver(oddor_driver);

MODULE_DESCRIPTION("Driver for the ZSC ODDOR-GEAR USB shifter (478a:7353)");
MODULE_LICENSE("GPL");
