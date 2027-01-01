#ifndef __MT6370_PMU_FLED_H
#define __MT6370_PMU_FLED_H

/* Torch/FLED: on != 0 = on, 0 = off; percent (5..100, clamped in the
 * driver) sets power and is ignored when off. Returns 0 on success,
 * negative on I2C error. */
extern int mt6370_fled_torch(int on, int percent);

#endif /* __MT6370_PMU_FLED_H */
