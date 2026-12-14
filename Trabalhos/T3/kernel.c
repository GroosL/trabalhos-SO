// Schedulers
#define SCHED_RR 0
#define SCHED_PRIO 1
#define SCHEDULER SCHED_PRIO

#define PAGE_ALGO_FIFO 0
#define PAGE_ALGO_LRU 1

#define PAGE_ALGO PAGE_ALGO_FIFO

// Limites
#define NPROC 8
#define TAM_PILHA 64
#define TAM_QUADRO 16
#define TAM_BUF 16
#define QUANTUM 4
#define MAXMETRICS 64

// Estados
#define DEAD 0
#define READY 1
#define RUNNING 2
#define BLOCKED 3

// Syscalls
#define SO_LE 0
#define SO_ESCREVE 1
#define SO_CRIA_PROC 2
#define SO_MATA_PROC 3
#define SO_ESPERA_PROC 4
#define SO_GET_PID 5

#define QUADRO_SISTEMA ((int*)0xEFE0)

#define TAM_QUADRO_FISICO 512
#define NUM_QUADROS 32

struct ProcMetrics {
  int pid;
  int tCreated;
  int tEnded;
  int numPreemptions;
  int numChanges;
  int numSyscalls;
  int numState[4];
  int tTotalState[4];
  int tStateChange;
  int tUnblock;
  int sumResponses;
  int numResponses;
  int numPageFaults;
};
#define ProcMetrics struct ProcMetrics

struct Proc {
  int pid;
  int state;
  int quadro[TAM_QUADRO];
  int pilha[TAM_PILHA]; // Talvez mover para um vetor de pilhas?
  int waitpid;
  int wait_io;
  int priority; // Escala de 1000

  struct Proc* qnext; // Lista encadeada porque o N eh muito pequeno para se importar com a performance, entao foquei na simplicidade

  ProcMetrics metr;

  int pt[256];
  int quadro_pilha;
  int quadro_dados;
  int appId;
};
#define Proc struct Proc

struct Frame {
  int occupied;
  int pid;
  int pagVirt;
  int alocTime;
  int age;
  int evictable; // 1 se for codigo e 0 se for dados/pilha
};
#define Frame struct Frame

struct DiskApp {
  int sector;
  int nPages;
  int nPreload; // paginas extras
};
#define DiskApp struct DiskApp

#define NUM_APPS 6

//apps
#define INIT 0
#define FILHO 1
#define PRIMOS 2
#define RNG 3
#define SHELL 4
#define SEGFAULT 5
DiskApp apps[NUM_APPS] = {
  { 0, 3, 0 },  // INIT: setor 0, 3 paginas
  { 3, 3, 0 },  // FILHO: setor 3, 3 paginas
  { 6, 4, 0 },  // PRIMOS: setor 6, 4 paginas
  { 10, 4, 0 }, // RNG: setor 10, 4 paginas
  { 14, 5, 1 }, // SHELL: setor 14, 5 paginas
  { 19, 5, 2 }, // SEGFAULT: setor 19, 3 paginas
};

// Variaveis globais
Proc* p_idle;
Proc procs[NPROC];
Proc* up; // Processo atual
int nextpid;

int primeiro_quadro;
Frame quadros[NUM_QUADROS];

ProcMetrics metrics[MAXMETRICS];
int numMetrics = 0;

int quantumRestante = QUANTUM;

Proc* runq_head;
Proc* runq_tail;

int kbd_buf[TAM_BUF];
int kbd_head = 0;
int kbd_tail = 0;
int kbd_count = 0;

// Metricas
int clockTicks = 0;
int metr_createdProcs = 0;
int metr_idleTime = 0;
int metr_totalPreempt = 0;
int metr_intClock = 0;
int metr_intKey = 0;
int metr_syscalls = 0;

// Definicao das funcoes

// Scheduler e contexto
void salvaContexto(void);
void restauraContexto(void);
void sched(void);
int sys_wait(int pid);
void runq_put(Proc* p);
void runq_put_prio(Proc* p);
Proc* runq_get(void);
void ready(Proc* p);
void yield(void);
void timerTick(void);
void updatePriority(void);
void changeState(Proc* p, int newState);
void countSyscall(void);

// Processos
Proc* sys_newproc(int appId);
int sys_killproc(int pid);

int die(void);
int kill(int pid);

int sys_getpid(void);

void idle(void);

int fim_kernel(void);

// Memoria
void palloc_init(void);
int palloc(int pid, int pagVirt, int evictable);
void pfree(int q);
void lru_tick(void);
int escolheVitima(void);

void pageFault(void);
void segfault(void);

void disco_le_setor(int face, int trilha, int setor, int dest_ram); // funcao da ponte
void disco_escreve_setor(int face, int trilha, int setor, int dest_ram);

// Inicializacao
void procinit(void);
void halt(void);
void init(void);

// Metricas
void printMetrics(void);

// IO
void received_key(int c);
void write_char(int c);
void espera_interrupcao(void);

// Funcoes do kernel 
void kputs(char *s);
void kprint_int(int v);
int kgetchar(void);
int kstrcmp(char* l, char* r);

void disco_le_lba(int lba, int dest_ram);
void disco_escreve_lba(int lba, int src_ram);

Proc*
pfind(int pid)
{
  int i;
  Proc* p;
  for (i = 0; i < NPROC; i++) {
    p = &procs[i];
    if (p->pid == pid) {
      if (p->state != DEAD) {
        return p;
      }
      return 0;
    }
  }
  return 0;
}

void
pwake(int pid)
{
  int i;
  Proc* p;
  for (i = 0; i < NPROC; i++) {
    p = &procs[i];
    if (p->state == BLOCKED && p->waitpid == pid) {
      p->waitpid = 0;
      ready(p);
    }
  }
}

void
salvaContexto(void)
{
  if (!up) 
    return;
  
  int i;
  for (i = 0; i < TAM_QUADRO; i++) {
    up->quadro[i] = QUADRO_SISTEMA[i];
  }
}

void
restauraContexto(void)
{
  if (!up)
    return;

  int i;
  for (i = 0; i < TAM_QUADRO; i++) {
    QUADRO_SISTEMA[i] = up->quadro[i];
  }
}


void
sched(void) {
  salvaContexto();
  
  if (up != 0 && up != p_idle) {
    if (up->state != DEAD)
      updatePriority();

    if (up->state == RUNNING)
      ready(up);
  }
  else if (up == p_idle && up->state == RUNNING) {
    changeState(p_idle, BLOCKED);
  }

  up = runq_get();
  
  int i, alive = 0;
  if (up == 0) {
    Proc* p;
    for (i = 0; i < NPROC; i++) {
      p = &procs[i];
      if (p->state != DEAD && p != p_idle) {
        alive = 1;
        break;
      }
    }
    if (!alive) return;
    up = p_idle;
  }
  changeState(up, RUNNING);
  quantumRestante = QUANTUM;
  restauraContexto();
}

Proc* 
sys_newproc(int appId)
{
  countSyscall();
  Proc* p = 0;
  int i;
  for (i = 0; i < NPROC; i++) {
    if (procs[i].state == DEAD) {
      p = &procs[i];
      break;
    }
  }
  
  // Tabela cheia
  if (p == 0) 
    return 0;
  
  if (appId < 0 || appId >= NUM_APPS)
    return 0;

  DiskApp *app = &apps[appId];

  for (i = 0; i < TAM_QUADRO; i++) 
    p->quadro[i] = 0;

  p->pid = nextpid++;

  int q_dados = palloc(p->pid, 128, 0);
  int q_pilha = palloc(p->pid, 127, 0);
  
  if (q_dados == -1 || q_pilha == -1) {
    if (q_dados != -1) pfree(q_dados); 
    if (q_pilha != -1) pfree(q_pilha); 
    return 0; 
  }

  p->appId = appId;
  p->quadro_dados = q_dados;
  p->quadro_pilha = q_pilha;
  
  int *dados = (int *)(q_dados * TAM_QUADRO_FISICO);

  for (i = 0; i < 256; i++) {
    dados[i] = 0;
    p->pt[i] = 0;
  }

  disco_le_lba(app->sector, q_dados * TAM_QUADRO_FISICO);

  p->pt[128] = 0xE000 | q_dados;
  p->pt[255] = 0xE000 | q_pilha;

  for (i = 1; i <= app->nPreload; i++) {
    int qp = palloc(p->pid, i, 0);
    if (qp == -1) {
      int j;
      for (j = 1; j < i; j++) {
        pfree(p->pt[j] & 0x1FFF);
      }
      pfree(q_dados);
      pfree(q_pilha);
      return 0;
    }
    disco_le_lba(app->sector + i, qp * TAM_QUADRO_FISICO);
    p->pt[i] = 0x6000 | qp;
    p->pt[128 + i] = 0x6000 | qp;
  }

  p->quadro[6] = 0xFFFE;
  p->quadro[7] = 0;
  p->quadro[8] = 0x4000;
  p->quadro[12] = (int)p->pt;

  p->waitpid = 0;
  p->wait_io = 0;
  p->priority = 500;

  // Metricas
  p->metr.pid = p->pid;
  p->metr.tCreated = clockTicks;
  p->metr.tEnded = 0;
  p->metr.numPreemptions = 0;
  p->metr.numChanges = 0;
  p->metr.numSyscalls = 0;
  p->metr.tStateChange = clockTicks;
  p->metr.tUnblock = clockTicks;
  p->metr.sumResponses = 0;
  p->metr.numResponses = 0;
  p->metr.numPageFaults = 0;
  for (i = 0; i < 4; i++) {
    p->metr.numState[i] = 0;
    p->metr.tTotalState[i] = 0;
  }
  metr_createdProcs++;

  ready(p);

  return p;
}

int
die(void)
{
  int i;
  changeState(up, DEAD);
  up->metr.tEnded = clockTicks;
  if (numMetrics < MAXMETRICS && up != p_idle) {
    metrics[numMetrics] = up->metr;
    numMetrics++;
  }

  for (i = 0; i < 128; i++) {
    if ((up->pt[i] & 0xC000) != 0) { // tipo != 0
      int q = up->pt[i] & 0x1FFF; // 13 bits inferiores
      pfree(q);
      up->pt[i] = 0;
    }
  }
  if (up->quadro_dados > 0) {
    pfree(up->quadro_dados);
    up->quadro_dados = 0;
  }

  if (up->quadro_pilha > 0) {
    pfree(up->quadro_pilha);
    up->quadro_pilha = 0;
  }

  pwake(up->pid);
  sched();
  if (!up) {
    kputs("Aperte qualquer tecla para mostrar metricas\n");
    kgetchar();
    printMetrics();
    halt();
  }
  return 0;
}

int
kill(int pid)
{
  Proc* p = pfind(pid);
  int i;

  if (p) {
    changeState(p, DEAD);
    for (i = 0; i < 128; i++) {
      if ((p->pt[i] & 0xC000) != 0) { // tipo != 0
        int q = p->pt[i] & 0x1FFF; // 13 bits inferiores
        pfree(q);
        p->pt[i] = 0;
      }
    }
    if (p->quadro_dados > 0) {
      pfree(p->quadro_dados);
      p->quadro_dados = 0;
    }
    if (p->quadro_pilha > 0) {
      pfree(p->quadro_pilha);
      p->quadro_pilha = 0;
    }
    p->metr.tEnded = clockTicks;
    if (numMetrics < MAXMETRICS && p != p_idle) {
      metrics[numMetrics] = p->metr;
      numMetrics++;
    }
    pwake(pid);
    return 0;
  }
  return -1;
}

int
sys_killproc(int pid)
{
  countSyscall();
  if (pid == 0 || pid == up->pid)
    return die();
  else
    return kill(pid);
}

void
procinit(void)
{
  nextpid = 0; // pid 0 eh o processo idle
  up = 0;
  runq_head = 0;
  runq_tail = 0;

  int i;
  for (i = 0; i < NPROC; i++) {
    procs[i].state = DEAD;
    procs[i].waitpid = 0;
    procs[i].wait_io = 0;
  }
  
  palloc_init();
  
  p_idle = &procs[0];
  p_idle->pid = nextpid++;
  p_idle->quadro[6] = (int)&p_idle->pilha[TAM_PILHA];
  p_idle->quadro[7] = (int)idle;
  p_idle->quadro[8] = 0x8000;
  p_idle->state = BLOCKED;

  sys_newproc(INIT);
  up = runq_get();
  changeState(up, RUNNING);
  restauraContexto();
}

int
sys_wait(int pid)
{
  countSyscall();
  if (pid <= 0 || pid == up->pid || pid >= nextpid)
    return -1;
  
  Proc* p = pfind(pid);

  if (!p) 
    return 0;
  
  up->metr.numChanges++;
  changeState(up, BLOCKED);
  up->waitpid = pid;
  QUADRO_SISTEMA[0] = 0;
  sched();

  return QUADRO_SISTEMA[0];
}

void
received_key(int c)
{
  metr_intKey++;
  int i;
  Proc* p = 0;
  
  for (i = 0; i < NPROC; i++) {
    if (procs[i].state == BLOCKED && procs[i].wait_io == 1) {
      p = &procs[i];
      break;
    }
  }

  if (p != 0) {
    p->quadro[0] = c;
    p->wait_io = 0;
    ready(p);
    if (up == p_idle) 
      sched();
  }
  else if (kbd_count < TAM_BUF) {
    kbd_buf[kbd_tail] = c;
    kbd_tail = (kbd_tail + 1) % TAM_BUF;
    kbd_count++;
  }
}

int
sys_read(void)
{
  countSyscall();
  if (kbd_count > 0) {
    int c = kbd_buf[kbd_head];
    kbd_head = (kbd_head + 1) % TAM_BUF;
    kbd_count--;
    return c;
  }
  else {
    up->metr.numChanges++;
    changeState(up, BLOCKED);
    up->wait_io = 1;
    sched();
    return QUADRO_SISTEMA[0];
  }
}

int
sys_write(int c)
{
  countSyscall();
  if (c == '\0') return 0;
  write_char(c);
  return 1;
}

int
sys_getpid(void)
{
  countSyscall();
  return up->pid;
}

void
runq_put(Proc* p)
{
  p->qnext = 0;

  if (runq_tail == 0) {
    runq_head = p;
    runq_tail = p;
  }
  else {
    runq_tail->qnext = p;
    runq_tail = p;
  }
}

Proc*
runq_get(void)
{
  Proc* p = runq_head;
  if (p != 0) {
    runq_head = runq_head->qnext;
    p->qnext = 0;
    if (runq_head == 0)
      runq_tail = 0;
  }

  return p;
}

void
ready(Proc* p)
{
  if (p == 0)
    return;

  changeState(p, READY);
  
  if (SCHEDULER == SCHED_RR)
    runq_put(p);
  else
    runq_put_prio(p);
}

void
yield(void)
{
  if (up != 0 && up->state == RUNNING) {
    sched();
  }
}

void
timerTick(void)
{
  clockTicks++;
  metr_intClock++;
  if (PAGE_ALGO == PAGE_ALGO_FIFO)
    lru_tick();

  if (up == p_idle) {
    metr_idleTime++;
    if (runq_head != 0) sched();
    return;
  }

  if (up == 0 || up->state != RUNNING)
    return;

  if (--quantumRestante <= 0) {
    metr_totalPreempt++;
    up->metr.numPreemptions++;
    yield();
  }
}

void
updatePriority(void)
{
  int texec = QUANTUM - quantumRestante;
  int f = (texec * 1000) / QUANTUM;
  up->priority = (up->priority + f) / 2;
}

void
runq_put_prio(Proc* p)
{
  if (runq_tail == 0) {
    runq_head = p;
    runq_tail = p;
    p->qnext = 0;
  }
  else if (p->priority < runq_head->priority) {
    p->qnext = runq_head;
    runq_head = p;
  }
  else {
    Proc* curr = runq_head;

    while (curr != 0) {
      if (curr->qnext == 0 || curr->qnext->priority > p->priority) {
        p->qnext = curr->qnext;
        curr->qnext = p;
        if (p->qnext == 0)
          runq_tail = p;
        break;
      }
      curr = curr->qnext;
    }
  }
}

void
idle(void)
{
  while(1)
    espera_interrupcao();
}

void
countSyscall(void)
{
  metr_syscalls++;
  if (up != 0)
    up->metr.numSyscalls++;
}

void
changeState(Proc* p, int newState)
{
  if (p == 0 || p->state == newState)
    return;

  int delta = clockTicks - p->metr.tStateChange;
  p->metr.tTotalState[p->state] = p->metr.tTotalState[p->state] + delta;

  if (p->state == BLOCKED && newState == READY) {
    p->metr.tUnblock = clockTicks;
  }
  else if (p->state == READY && newState == RUNNING) {
    if (p->metr.tUnblock >= 0) {
      p->metr.sumResponses = p->metr.sumResponses + (clockTicks - p->metr.tUnblock);
      p->metr.numResponses++;
      p->metr.tUnblock = -1;
    }
  }

  p->state = newState;
  p->metr.numState[newState]++;
  p->metr.tStateChange = clockTicks;
}

void
kputs(char *s)
{
  char *p = s;
  while (*p != '\0') 
    write_char(*p++);
}

void
kprint_int(int v)
{
  char buf[8];
  int i = 0;

  if (v < 0) {
    write_char('-');
    v = -v;
  }
  
  if (v == 0) {
    buf[0] = '0';
    i = 1;
  }

  while (v > 0) {
    buf[i++] = (v % 10) + '0';
    v /= 10;
  }

  while (i--)
    write_char(buf[i]);
}

void
getEnter(void)
{
  kgetchar();
}

void
printMetrics(void)
{
  kputs("\nNum de processos criados: ");
  kprint_int(metr_createdProcs);

  kputs("\nTempo total de execucao e idle: ");
  kputs("\t Execucao: ");
  kprint_int(clockTicks);
  kputs("\t ");
  kputs(" Idle: ");
  kprint_int(metr_idleTime);

  kputs("\nNum de interrupcoes de clock e teclado: ");
  kputs("\t Clock: ");
  kprint_int(metr_intClock);
  kputs("\t Teclado: ");
  kprint_int(metr_intKey);

  kputs("\nNum de preempcoes, syscalls: ");
  kputs("\t Preempcoes: ");
  kprint_int(metr_totalPreempt);
  kputs("\t Syscalls: ");
  kprint_int(metr_syscalls);
 
  int i;
  ProcMetrics *m;
  for (i = 0; i < numMetrics; i++) {
    getEnter();
    m = &metrics[i];
    
    kputs("\nPID: ");
    kprint_int(m->pid);
  
    kputs("\nTempo de criacao, termino e retorno: ");
    kputs("\tCriacao: ");
    kprint_int(m->tCreated);
    kputs("\tTermino: ");
    kprint_int(m->tEnded);
    kputs("\tRetorno: ");
    kprint_int(m->tEnded - m->tCreated);

    kputs("\nTempo e vezes em cada estado: ");
    kputs("\t READY: ");
    kprint_int(m->tTotalState[READY]);
    kputs("t em ");
    kprint_int(m->numState[READY]);
    kputs(" vezes");

    kputs("\t RUNNING: ");
    kprint_int(m->tTotalState[RUNNING]);
    kputs("t em ");
    kprint_int(m->numState[RUNNING]);
    kputs(" vezes");

    kputs("\t BLOCKED: ");
    kprint_int(m->tTotalState[BLOCKED]);
    kputs("t em ");
    kprint_int(m->numState[BLOCKED]);
    kputs(" vezes");

    kputs("\nNum de preempcoes e page faults: ");
    kputs("\t Preempcoes: ");
    kprint_int(m->numPreemptions);
    kputs("\t Page faults: ");
    kprint_int(m->numPageFaults);

    kputs("\nNum de trocas voluntarias: ");
    kprint_int(m->numChanges);

    kputs("\nNum de syscalls: ");
    kprint_int(m->numSyscalls);

    kputs("\nTempo medio de resposta: ");
    if (m->numResponses > 0)
      kprint_int(m->sumResponses / m->numResponses);
    else
      kprint_int(0);

    kputs("\nAperte qualquer tecla para ir para o proximo processo");
 }
}

void
disco_le_lba(int lba, int dest_ram)
{
  int setor = lba % 18;
  int trilha = (lba / 18) % 40;
  int face = (lba / 18) / 40;
  disco_le_setor(face, trilha, setor, dest_ram);
}

void 
disco_escreve_lba(int lba, int src_ram)
{
  int setor = lba % 18;
  int trilha = (lba / 18 % 40);
  int face = (lba / 18) / 40;
  disco_escreve_setor(face, trilha, setor, src_ram);
}

void
palloc_init(void)
{
  int i;
  primeiro_quadro = (fim_kernel() + 511) / 512;
  Frame* q;
  for (i = 0; i < NUM_QUADROS; i++) {
    q = &quadros[i];
    q->age = 0;
    q->alocTime = 0;
    q->occupied = 0;
    q->pagVirt = 0;
    q->pid = 0;
    q->evictable = 0;
  }
}

int
palloc(int pid, int pagVirt, int evictable)
{
  int i;
  Frame *f;
  for (i = 0; i < NUM_QUADROS; i++) {
    f = &quadros[i];
    if (f->occupied == 0) {
      f->occupied = 1;
      f->pid = pid;
      f->pagVirt = pagVirt;
      f->evictable = evictable;
      f->alocTime = clockTicks;
      f->age = 0;
      return primeiro_quadro + i;
    }
  }

  int vitima = escolheVitima();
  if (vitima == -1)
    return -1;
  
  Proc *p = pfind(quadros[vitima].pid);

  if (p) {
    int tipo = (p->pt[quadros[vitima].pagVirt] >> 14) & 3;
    if (tipo == 3) {
      int setor = apps[p->appId].sector + quadros[vitima].pagVirt;
      disco_escreve_lba(setor, (primeiro_quadro + vitima) * TAM_QUADRO_FISICO);
    }
    p->pt[quadros[vitima].pagVirt] = 0;
    if (quadros[vitima].pagVirt > 0) {
      p->pt[128 + quadros[vitima].pagVirt] = 0;
    }
  }

  quadros[vitima].occupied = 1;
  quadros[vitima].pid = pid;
  quadros[vitima].pagVirt = pagVirt;
  quadros[vitima].evictable = evictable;
  quadros[vitima].alocTime = clockTicks;
  quadros[vitima].age = 0;
  return primeiro_quadro + vitima;
}

void
pfree(int q)
{
  int id = q - primeiro_quadro;

  if (id >= NUM_QUADROS || id < 0)
    return;
  
  Frame *f = &quadros[id];
  f->age = 0;
  f->alocTime = 0;
  f->evictable = 0;
  f->occupied = 0;
  f->pagVirt = 0;
  f->pid = 0;
}

void
pageFault(void)
{
  if (!up) return;
  
  up->metr.numPageFaults++;
  int ipFalta = QUADRO_SISTEMA[7];
  int pagVirt = ipFalta / TAM_QUADRO_FISICO;

  DiskApp *app = &apps[up->appId];

  if (pagVirt >= 128 || pagVirt >= app->nPages || up->pt[pagVirt] != 0) {
    kputs("Falha de pagina ilegal no PID: ");
    kprint_int(up->pid);
    kputs(" no IP: ");
    kprint_int(QUADRO_SISTEMA[7]);
    kputs(". Matando processo!\n");
    die();
    return;
  }
  
  int q = palloc(up->pid, pagVirt, 1);
  if (q == -1) {
    kputs("\nSem memoria disponivel!\n");
    die();
    return;
  }

  int setorDisco = app->sector + pagVirt;
  disco_le_lba(setorDisco, q * TAM_QUADRO_FISICO);

  up->pt[pagVirt] = 0x6000 | q;
  if (pagVirt > 0) 
    up->pt[128 + pagVirt] = 0x6000 | q;
}

void
lru_tick(void)
{
  int i;
  for (i = 0; i < NUM_QUADROS; i++) {
    Frame *f = &quadros[i];
    if (f->occupied && f->evictable) {
      Proc *p = pfind(f->pid);
      if (p) {
        int acess = 0;
        if (p->pt[f->pagVirt] & 0x2000) {
          acess = 1;
          p->pt[f->pagVirt] &= ~0x2000;
        }
        if (f->pagVirt > 0 && (p->pt[128 + f->pagVirt] & 0x2000)) {
          acess = 1;
          p->pt[128 + f->pagVirt] &= ~0x2000;
        }

        f->age = (f->age >> 1) & 0x3FFF;
        if (acess)
          f->age |= 0x4000;
      }
    }
  }
}

int
escolheVitima(void)
{
  Frame *f;
  int i, minTime = 0, minAge = 0, choice = -1;
  for (i = 0; i < NUM_QUADROS; i++) {
    f = &quadros[i];
    
    if (f->occupied && f->evictable) {
      if (PAGE_ALGO == PAGE_ALGO_FIFO) {
        if (f->alocTime < minTime || choice == -1) {
          choice = i;
          minTime = f->alocTime;
        }
      }
      else {
        if (f->age < minAge || choice == -1) {
          choice = i;
          minAge = f->age;
        }
      }
    }
  }
  return choice;
}

void
segfault(void)
{
  if (!up) return;
  kputs("Segfault no PID: ");
  kprint_int(up->pid);
  kputs(" no IP: ");
  kprint_int(QUADRO_SISTEMA[7]);
  kputs(". Matando processo!\n");
  die();
}
