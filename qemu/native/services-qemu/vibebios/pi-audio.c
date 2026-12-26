/* SPDX-License-Identifier: GPL-3.0-only */
#include "pi-drivers.h"
#include "pi-audio.h"

const struct vb_pi_audio_ops vb_pi_audio={
    .h=VB_PI_HEADER(VB_PI_AUDIO,vb_pi_audio_ops),
    .init=pi_audio_init,
    .status=pi_audio_status,
    .submit=pi_audio_submit,
    .cancel=pi_audio_cancel,
    .service=pi_audio_service,
    .shutdown=pi_audio_shutdown,
};
