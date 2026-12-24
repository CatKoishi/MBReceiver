#ifndef CRITICAL_H
#define CRITICAL_H

//临界区，用于成组读写与中断共享的变量。不可嵌套
void IRQ_Lock(void);
void IRQ_Unlock(void);

#endif /* CRITICAL_H */
