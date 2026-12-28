#ifndef __MT6370_PMU_FLED_H
#define __MT6370_PMU_FLED_H

/* MT6370 FLED1 torch: on != 0 = on, 0 = off. Returns 0 on success, negative on I2C error. */
extern int mt6370_fled_torch(int on);

#endif /* __MT6370_PMU_FLED_H */
