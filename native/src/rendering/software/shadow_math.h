#pragma once
#include <cmath>
namespace aether::rendering::software::shadow_math {
// GL16 nodes and weights fixed before precision-corpus execution.
// Desenfoque menor que un pixel (blur < 1, sigma < 1/2): la gaussiana cambia mas
// deprisa que el pixel y Gauss-Legendre sobre el pixel entero falla en el escalon.
// Ahi la integral va en forma cerrada: la primitiva de Phi((x-a)/s) es
// s*Psi((x-a)/s), con Psi(t) = t*Phi(t)+phi(t), y con t >= 0 se usa
// Psi(t) = t+Psi(-t) para no restar dos numeros grandes casi iguales. Con blur
// >= 1 sigue la cuadratura de siempre, asi que esas sombras no cambian un byte.
inline constexpr double exact_below_sigma=.5;
inline double psi(double t) noexcept {return t*(.5*std::erfc(-t*0.70710678118654752440))+0.39894228040143267794*std::exp(-.5*t*t);}
inline double ramp(double lo,double hi,double a,double s) noexcept {
 const double t0=(lo-a)/s,t1=(hi-a)/s;
 if(t0>=0) return (hi-lo)+s*(psi(-t1)-psi(-t0));
 return s*(psi(t1)-psi(t0));
}
inline double exact(double lo,double hi,double a,double b,double sigma) noexcept {
 return ramp(lo,hi,a,sigma)-ramp(lo,hi,b,sigma);
}
inline double integral(double lo,double hi,double a,double b,double sigma) noexcept {
 if(hi<=lo || b<=a) return 0;
 if(sigma==0) return std::fmax(0.0,std::fmin(hi,b)-std::fmax(lo,a));
 if(sigma<exact_below_sigma) return exact(lo,hi,a,b,sigma);
 constexpr double nodes[]{.095012509837637440185,.28160355077925891323,.45801677765722738634,.61787624440264374845,.75540440835500303390,.86563120238783174388,.94457502307323257608,.98940093499164993260};
 constexpr double weights[]{.18945061045506849629,.18260341504492358887,.16915651939500253819,.14959598881657673208,.12462897125553387205,.09515851168249278481,.06225352393864789286,.02715245941175409485};
 const double mid=(lo+hi)/2,half=(hi-lo)/2,den=sigma*std::sqrt(2.0);
 const auto value=[&](double x){
  const double u=(x-a)/den,v=(x-b)/den;
  // Phi(u)-Phi(v), evaluated in the appropriate tail.
  if(v>=0) return .5*(std::erfc(v)-std::erfc(u));
  if(u<=0) return .5*(std::erfc(-u)-std::erfc(-v));
  return 1-.5*(std::erfc(u)+std::erfc(-v));
 };
 double sum=0;for(int i=0;i<8;++i)sum+=weights[i]*(value(mid-half*nodes[i])+value(mid+half*nodes[i]));
 return half*sum;
}
// La misma integral sin evaluar erfc cuando [lo,hi] queda a 6 sigma*sqrt(2) o mas
// de ambos bordes de [a,b]. Alli erfc(u)+erfc(-v) <= 2*erfc(6) = 4.3e-17, menos que
// 2^-53, asi que cada nodo vale exactamente 1.0 en doble precision y la cuadratura
// es la misma suma de pesos. En cualquier otro caso, y con la forma cerrada,
// delega en integral().
inline double integral_deep(double lo,double hi,double a,double b,double sigma) noexcept {
 if(hi<=lo || b<=a) return 0;
 if(sigma==0) return std::fmax(0.0,std::fmin(hi,b)-std::fmax(lo,a));
 const double den=sigma*std::sqrt(2.0);
 if(sigma<exact_below_sigma || !((lo-a)/den>=6 && (hi-b)/den<=-6)) return integral(lo,hi,a,b,sigma);
 constexpr double weights[]{.18945061045506849629,.18260341504492358887,.16915651939500253819,.14959598881657673208,.12462897125553387205,.09515851168249278481,.06225352393864789286,.02715245941175409485};
 const double half=(hi-lo)/2;
 double sum=0;for(int i=0;i<8;++i)sum+=weights[i]*(1.0+1.0);
 return half*sum;
}
// Cobertura separable de la sombra: total menos la parte bajo la caja excluida.
// Una sola expresion para el oraculo y para el rasterizado por tramos.
inline double cover(double column_all,double row_all,double column_excluded,double row_excluded) noexcept {
 return column_all*row_all-column_excluded*row_excluded;
}
inline bool bounded(double value,double upper) noexcept {
 return std::isfinite(value) && value>=-1e-12 && value<=upper+1e-12;
}
}
