#ifdef __cplusplus
extern "C" {
#endif
void *hl_create(const char *,const char *,const char *,const char *,const char *,int);
const char *hl_query(void *,const char *,const char *,int,int);
const char *hl_error(void);
void hl_destroy(void *);
void hl_reset(void *);
#ifdef __cplusplus
}
#endif
