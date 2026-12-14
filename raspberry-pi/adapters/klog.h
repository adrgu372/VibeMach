/* UART/HDMI are the diagnostic log; deliberately no persistent filesystem. */
static inline int klog_save(const char *unused){(void)unused;return -1;}
