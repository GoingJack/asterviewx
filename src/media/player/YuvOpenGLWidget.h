#pragma once

#include "media/VideoFrame.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>

class YuvOpenGLWidget final : public QOpenGLWidget, protected QOpenGLFunctions {
  Q_OBJECT

 public:
  explicit YuvOpenGLWidget(QWidget* parent = nullptr);
  ~YuvOpenGLWidget() override;

  VideoFramePtr currentFrame() const {
    return displayedFrame_ ? displayedFrame_ : pendingFrame_;
  }

 public slots:
  void present(VideoFramePtr frame);
  void clearFrame();

 signals:
  void renderFpsChanged(double fps);
  void initializationFailed();

 protected:
  void showEvent(QShowEvent* event) override;
  void initializeGL() override;
  void paintGL() override;
  void resizeGL(int width, int height) override;

 private:
  void initializeShader();
  void initializeTextures(const QSize& size);
  void destroyTextures();
  void uploadPlane(int index, const VideoFrame& frame);
  QRect fittedViewport(const QSize& frameSize) const;

  QOpenGLShaderProgram shader_;
  QOpenGLBuffer vertexBuffer_;
  GLuint textures_[3]{};
  GLenum planeFormat_ = GL_RED;
  QSize textureSize_;
  // libVLC aligns individual planes to 8 bytes.  Keep a tight staging buffer
  // for uploads so every OpenGL driver receives exactly width × height bytes.
  std::array<QByteArray, 3> uploadBuffers_;

  QMutex pendingMutex_;
  VideoFramePtr pendingFrame_;
  VideoFramePtr displayedFrame_;
  QElapsedTimer fpsClock_;
  int renderedFrames_ = 0;
};
