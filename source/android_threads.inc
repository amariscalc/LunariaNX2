/* A cooperative scheduler calls android_select then retries blocked calls.
 * false signals a suspended call when android_waiting() reports true. */
bool android_attach(AndroidRuntime *s,unsigned id)
{
    if (!id || id>THREADS || s->t[id-1].active) return false;
    s->t[id-1]=(GuestThread){.active=true,.locale=UINT64_MAX};
    return true;
}
bool android_select(AndroidRuntime *s,unsigned id)
{
    if (!id || id>THREADS || !s->t[id-1].active || s->t[id-1].done) return false;
    s->current=id-1;
    return true;
}
bool android_waiting(const AndroidRuntime *s) { return s->t[s->current].waiting; }
bool android_finish_thread(AndroidRuntime *s,U value)
{
    GuestThread *t=s->t+s->current;
    if (!t->active || t->done) return false;
    for (unsigned pass=0;pass<4;pass++) {
        for (unsigned k=0;k<KEYS;k++) if (s->keys[k] && t->values[k] && s->dtors[k]) {
            U arg=t->values[k],r;
            t->values[k]=0;
            if (!callback(s,s->dtors[k],arg,0,0,1,&r)) return false;
        }
    }
    t->ret=value;t->done=true;
    if (t->detached) t->active=false;
    return true;
}
static GuestLock *lock_at(AndroidRuntime *s,U addr)
{
    GuestLock *empty=NULL;
    for (unsigned i=0;i<LOCKS;i++) {
        if (s->locks[i].addr==addr) return s->locks+i;
        if (!empty && !s->locks[i].addr) empty=s->locks+i;
    }
    if (empty) *empty=(GuestLock){.addr=addr};
    return empty;
}
static bool park(GuestThread *t) { t->waiting=true;return false; }
static bool threads(PARAMS)
{
    START;
    unsigned me=s->current+1;
    GuestThread *t=&s->t[me-1];
    t->waiting=false;
    switch(op) {
    case OP_pthread_self: RET(me);
    case OP_pthread_detach: case OP_pthread_join: {
        if (!x || x>THREADS || !s->t[x-1].active) RET(3);
        GuestThread *other=&s->t[x-1];
        if (other->detached) RET(22);
        if (op==OP_pthread_detach) {
            other->detached=true;
            if (other->done) other->active=false;
            RET(0);
        }
        if (me==x) RET(35);
        if (!other->done) return park(t);
        if (y && !store_bytes(b,y,&other->ret,8)) return false;
        other->active=false;
        RET(0);
    }
    case OP_pthread_key_create:
        for (uint32_t i=0;i<KEYS;i++) if (!s->keys[i]) {
            if (!store_bytes(b,x,&i,4)) return false;
            s->keys[i]=true;s->dtors[i]=y;RET(0);
        }
        RET(11);
    case OP_pthread_key_delete: case OP_pthread_getspecific: case OP_pthread_setspecific:
        if (x>=KEYS || !s->keys[x]) RET(op==OP_pthread_getspecific ? 0 : 22);
        if (op==OP_pthread_getspecific) RET(t->values[x]);
        if (op==OP_pthread_setspecific) { t->values[x]=y; RET(0); }
        s->keys[x]=false;
        for (unsigned j=0;j<THREADS;j++) s->t[j].values[x]=0;
        RET(0);
    default:break;
    }
    if (!span(b,x,4,true)) return false;
    uint32_t v=0;
    if (op>=OP_pthread_mutexattr_destroy && op<=OP_pthread_mutexattr_settype) {
        if (op==OP_pthread_mutexattr_settype && y>2) RET(22);
        v=op==OP_pthread_mutexattr_settype ? (uint32_t)y : op==OP_pthread_mutexattr_destroy ? UINT32_MAX : 0;
        return store_bytes(b,x,&v,4);
    }
    if (op==OP_pthread_once) {
        if (!load_bytes(b,x,&v,4)) return false;
        if (v==2) RET(0);
        if (v==1) return park(t);
        if (v) RET(22);
        v=1;
        if (!store_bytes(b,x,&v,4)) return false;
        bool ok=callback(s,y,0,0,0,0,r);
        v=ok?2:0;
        *r=0;
        return store_bytes(b,x,&v,4) && ok;
    }
    if (op==OP_pthread_cond_init) {
        if (!x || y) RET(22); /* Default process-private clock only. */
        for (unsigned i=0;i<THREADS;i++) if (s->t[i].cond==x) RET(16);
        *r=0;return store_bytes(b,x,(Byte[48]){0},48);
    }
    if (op<=OP_pthread_cond_signal) {
        for (unsigned i=0;i<THREADS;i++) if (s->t[i].cond==x && !s->t[i].signaled) {
            if (op==OP_pthread_cond_destroy) RET(16);
            s->t[i].signaled=true;
            if (op==OP_pthread_cond_signal) break;
        }
        RET(0);
    }
    if (op==OP_pthread_cond_wait || op==OP_pthread_cond_timedwait) {
        if (!span(b,y,4,true)) return false;
        GuestLock *m=lock_at(s,y);
        if (!m) RET(11);
        bool expired=false;
        if (op==OP_pthread_cond_timedwait) {
            int64_t d[2];struct timespec now;
            if (!load_bytes(b,z,d,16)) return false;
            if (d[1]<0 || d[1]>=1000000000) RET(22);
            if (clock_gettime(CLOCK_REALTIME,&now)) RET(22);
            expired=d[0]<now.tv_sec || (d[0]==now.tv_sec && d[1]<=now.tv_nsec);
        }
        if (!t->cond) {
            if (m->owner!=me || m->depth!=1) RET(1);
            t->cond=x;m->owner=m->depth=0;
        }
        if (t->cond!=x) RET(22);
        if ((!expired && !t->signaled) || m->owner) return park(t);
        m->owner=me;m->depth=1;
        bool timed=!t->signaled;
        t->signaled=false;t->cond=0;
        RET(timed?110:0);
    }
    GuestLock *m=lock_at(s,x);
    if (!m) RET(11);
    if (op==OP_pthread_rwlock_init || op==OP_pthread_rwlock_destroy) {
        if (m->owner) RET(16);
        for (unsigned i=0;i<THREADS;i++) if (m->readers[i]) RET(16);
        if (op==OP_pthread_rwlock_init && y) RET(22);
        *m=(GuestLock){.addr=op==OP_pthread_rwlock_init?x:0};
        RET(0);
    }
    if (op==OP_pthread_mutex_init) {
        if (m->owner) RET(16);
        if (y && !load_bytes(b,y,&v,4)) return false;
        if (v>2) RET(22);
        m->type=v;RET(0);
    }
    if (op==OP_pthread_mutex_destroy) {
        if (m->owner) RET(16);
        memset(m,0,sizeof *m);RET(0);
    }
    if (op==OP_pthread_rwlock_unlock && m->readers[me-1]) { m->readers[me-1]--;RET(0); }
    if (op==OP_pthread_rwlock_unlock || op==OP_pthread_mutex_unlock) {
        if (m->owner!=me) RET(1);
        if (!--m->depth) m->owner=0;
        RET(0);
    }
    if (op==OP_pthread_rwlock_rdlock) {
        if (m->owner) return park(t);
        ++m->readers[me-1];RET(0);
    }
    if (op==OP_pthread_rwlock_wrlock)
        for (unsigned i=0;i<THREADS;i++) if (m->readers[i]) return park(t);
    if (m->owner) {
        if (m->owner==me && m->type==1) { ++m->depth;RET(0); }
        if (op==OP_pthread_mutex_trylock) RET(16);
        if (m->owner==me) RET(35);
        return park(t);
    }
    m->owner=me;m->depth=1;
    RET(0);
}
